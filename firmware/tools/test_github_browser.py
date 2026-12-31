#!/usr/bin/env python3
"""Exercise the shipped HTML+gzip in Chrome; emulate network board and reboot only.

Run with a lab-signed v1.5.0 lilygo_t3s3 export and its public key. --live
additionally checks a real public unsigned v1.5.0 GitHub asset tree. Never point
this harness at a physical modem. See INSTALL.md for prerequisites.
"""
import argparse, gzip, hashlib, json, subprocess, tempfile, threading
from typing import Any
from email.parser import BytesParser
from email.policy import default
from http.server import BaseHTTPRequestHandler, HTTPServer
from pathlib import Path
from urllib.parse import urlparse
from playwright.sync_api import sync_playwright
from test_github_transaction import build, FW
from ota_assets import embed


def run(args, tmp):
    exe = build(tmp)
    renderer = tmp / 'render'
    subprocess.run(['g++','-std=c++17','-I'+str(FW/'include'),str(FW/'src/webui_shared.cpp'),
                    str(FW/'tests/ota_host/render.cpp'),'-o',renderer],check=True)
    root = subprocess.check_output([renderer])
    rak = subprocess.check_output([renderer,'rak'])
    script = embed(FW,'lilygo_t3s3',tmp)
    assert len(rak)<=16384 and b'/ota.js' not in rak and b'/dfu/ble' in rak
    assert b"action='/update'" in root and b'/ota.js' in root
    print('Renderer bytes: ESP',len(root),'RAK',len(rak),'gzip JS',len(script))
    device: dict[str, Any] = dict(env='lilygo_t3s3',chip=9,revision=1,version='v1.4.2',trusted=True,boot='5'*32,
                  room=1310720,slot=65536,elf='0'*64,identity='openhop-app:lilygo_t3s3:v1.4.2')
    app=(args.bundle/'firmware.bin').read_bytes()
    # Python versions can differ in gzip OS metadata. Test the bytes that were
    # actually embedded and require identical decompressed program source.
    client=args.client_app.read_bytes() if args.client_app else app
    offset=client.find(script[:9])
    while offset>=0:
        packed=client[offset:offset+len(script)]
        if packed[10:]==script[10:]:
            assert gzip.decompress(packed)==gzip.decompress(script)
            script=packed
            break
        offset=client.find(script[:9],offset+1)
    assert offset>=0, 'Actual app does not include this client'
    installs=[]
    checked=[]
    problems=[]
    class Host(BaseHTTPRequestHandler):
        def log_message(self,format,*args): pass
        def reply(self,content,kind,code=200,gz=False):
            self.send_response(code)
            if gz: self.send_header('Content-Encoding','gzip')
            self.send_header('Content-Type',kind)
            self.send_header('Content-Length',str(len(content)))
            self.end_headers();self.wfile.write(content)
        def do_GET(self):
            if self.path=='/ota': self.reply(root,'text/html')
            elif self.path=='/': self.reply(b'<h1>Dashboard</h1>','text/html')
            elif self.path=='/rak': self.reply(rak,'text/html')
            elif self.path=='/ota.js':self.reply(script,'application/javascript',gz=True)
            elif self.path=='/api/ota':self.reply(json.dumps(device).encode(),'application/json')
            else:self.reply(b'','text/plain',404)
        def do_POST(self):
            try:
                assert self.headers.get('Origin')==origin, (self.path, 'wrong POST origin', self.headers.get('Origin'))
                assert self.headers['X-OpenHop-Boot']==device['boot']
                manifest=self.headers['X-OpenHop-Manifest']
                assert self.path in ('/api/ota/check','/api/ota/install')
                upload='check'
                if mode=='origin-error' and self.path=='/api/ota/check':
                    self.reply(b'Origin or boot changed. Reload this modem.','text/plain',409);return
                if self.path.endswith('install'):
                    data=self.rfile.read(int(self.headers['Content-Length']))
                    msg=BytesParser(policy=default).parsebytes(('Content-Type: '+self.headers['Content-Type']+'\r\n\r\n').encode()+data)
                    [part]=msg.iter_parts()
                    assert part.get_filename()=='openhop-modem-lilygo_t3s3-v1.5.0-ota.bin'
                    assert part.get_param('name',header='content-disposition')=='firmware'
                    payload=part.get_payload(decode=True);assert payload==app
                    installs.append(len(payload));upload=tmp/'received.bin';upload.write_bytes(payload)
                else:checked.append(manifest)
                result=subprocess.run([exe,args.bundle,manifest,upload],capture_output=True,text=True)
                code,text=result.stdout.strip().split(' ',1)
                if code=='200' and text=='rebooting':
                    # Explicit simulation of a new boot, not physical evidence.
                    device.update(boot='6'*32,slot=0x150000,version='v1.5.0',elf=app[176:208].hex(),
                                  identity='openhop-app:lilygo_t3s3:v1.5.0')
                self.reply(text.encode(),'text/plain',int(code))
            except Exception as err:
                problems.append(repr(err));self.reply(b'harness failure','text/plain',500)
    server=HTTPServer(('127.0.0.1',0),Host)
    origin='http://127.0.0.1:'+str(server.server_port)
    threading.Thread(target=server.serve_forever,daemon=True).start()
    mode='signed';external=[]
    def github(route):
        req=route.request;u=urlparse(req.url)
        if u.hostname=='127.0.0.1':return route.continue_()
        assert u.hostname in ('api.github.com','raw.githubusercontent.com')
        assert req.method=='GET' and not {'authorization','referer','cookie'} & set(req.all_headers())
        external.append(req.url)
        if mode=='live':return route.continue_()
        if mode=='offline':return route.abort()
        hdr={'Access-Control-Allow-Origin':'*'}
        if mode=='rate':return route.fulfill(status=429,headers=hdr,body='')
        if u.path.endswith('/releases/latest'):
            tag='v1.5.0'
            data=dict(tag_name=tag,draft=False,prerelease=mode=='preview',assets=[dict(
                name='openhop-modem-'+device['env']+'-v1.5.0.zip',state='uploaded',size=1)])
            return route.fulfill(json=data,headers=hdr)
        if u.path.endswith('/git/ref/tags/v1.5.0'):
            return route.fulfill(json={'ref':'refs/tags/v1.5.0','object':{'type':'commit','sha':'a'*40}},headers=hdr)
        assert u.path.startswith('/openhop-dev/openhop_modem/'+'a'*40+'/firmware/'+device['env']+'/')
        name=Path(u.path).name
        assert name in {'firmware.bin','manifest.json','firmware.json','ota.txt','SHA256SUMS.txt'}
        payload=((args.matrix/device['env'] if mode=='matrix' else args.bundle)/name).read_bytes()
        if mode=='corrupt' and name=='firmware.bin':payload=payload[:-1]+bytes([payload[-1]^1])
        return route.fulfill(body=payload,headers=hdr)
    try:
        with sync_playwright() as pw:
            browser=pw.firefox.launch() if args.browser=='firefox' else pw.chromium.launch(channel='chrome')
            print('Browser',args.browser,browser.version)
            t=browser.new_page(viewport={'width':1240,'height':850},color_scheme='dark')
            t.set_default_timeout(6000);t.on('pageerror',lambda e:problems.append(str(e)))
            # Intercept remote fixtures only. The server must see the native POST Origin.
            t.route('https://**/*',github);t.goto(origin+'/ota')
            def click(which): t.locator('#gh-'+which).click()
            def settle():t.locator('#gh-check:enabled').wait_for(timeout=30000)
            def snap(name):
                assert t.evaluate('document.documentElement.scrollWidth<=innerWidth')
                if args.shots:t.screenshot(path=str(args.shots/(name+'.png')),full_page=True)
            def msg():return t.locator('#gh-message').inner_text()
            assert not external
            assert t.locator("nav a[aria-current='page']").inner_text()=='OTA'
            assert t.locator('form[action="/update"]').is_visible()
            local=t.locator('form[action="/update"] button[type=submit]')
            assert local.is_disabled()
            # Exercise the production sidebar and dialog without rebooting anything.
            restart=t.locator('aside #restart')
            dialog=t.locator('#restart-confirm')
            t.evaluate("""window.restarts=[];document.getElementById('restart-post').addEventListener('submit',e=>{
                e.preventDefault();window.restarts.push([e.target.method,e.target.action,Array.from(new FormData(e.target))]);
            })""")
            restart.click()
            assert dialog.is_visible() and t.evaluate("document.activeElement.textContent==='Cancel'")
            t.keyboard.press('Enter')
            assert not dialog.is_visible() and not t.evaluate('window.restarts.length')
            restart.click();t.keyboard.press('Escape')
            assert not dialog.is_visible() and not t.evaluate('window.restarts.length')
            restart.click();dialog.locator('button[type=submit]').click()
            assert t.evaluate('window.restarts')==[['post',origin+'/reboot',[]]]
            t.goto(origin+'/ota')
            picker=t.locator('input[type=file]')
            picker.set_input_files(dict(name='firmware.bin',mimeType='application/octet-stream',buffer=b'test'))
            assert local.is_enabled()
            dialogs=[]
            def cancel_local(dialog):
                dialogs.append(dialog.message)
                dialog.dismiss()
            t.once('dialog',cancel_local);local.click()
            picker.set_input_files([])
            assert local.is_disabled() and len(dialogs)==1 and not external and not installs and not problems
            snap('ota')
            # Prevent only navigation: the uploader still runs its real submit handler.
            picker.set_input_files(dict(name='firmware.bin',mimeType='application/octet-stream',buffer=b'test'))
            t.evaluate("document.querySelector('form[action=\"/update\"]').addEventListener('submit',e=>e.preventDefault())")
            t.once('dialog',lambda d:d.accept());local.click()
            assert restart.is_disabled() and not installs
            t.goto(origin+'/rak');snap('rak');t.goto(origin+'/ota')
            if args.live:
                mode='live';click('check');settle();print('Public release:',msg(),flush=True)
                assert 'Unsigned release' in msg()
                click('pull');settle();assert 'SHA-256 matched' in msg() and not t.locator('#gh-install').is_visible()
                with t.expect_download() as file:click('save')
                blob=Path(file.value.path()).read_bytes()
                assert blob==(args.live/'firmware.bin').read_bytes()
                print('Live application byte match:',file.value.suggested_filename,len(blob),hashlib.sha256(blob).hexdigest())
            if args.matrix:
                mode='matrix'
                baseline=device.copy()
                targets=sorted(p.parent for p in args.matrix.glob('*/firmware.bin'))
                assert len(targets)==19
                for d in targets:
                    meta=(d/'ota.txt').read_text().split('|')
                    chip=int(meta[3]); rev=int(meta[4])
                    device.update(env=d.name,chip=chip,revision=rev,room=6553600,trusted=False,
                                  identity='openhop-app:'+d.name+':v1.4.2')
                    click('check');settle();assert 'Update available' in msg(),(d.name,msg())
                    click('pull');settle();assert 'SHA-256 matched' in msg(),(d.name,msg())
                    assert t.locator('#gh-save').get_attribute('download')=='openhop-modem-'+d.name+'-v1.5.0-ota.bin'
                    assert not t.locator('#gh-install').is_visible() and not checked and not installs
                    if chip==18:
                        device['revision']=1 if rev==301 else 301
                        click('check');settle();assert 'mismatch' in msg(),(d.name,msg())
                device.update(baseline)
                print('Local build tree: exact selection + verified download, no key:',len(targets),'plus wrong silicon rejection')
            for mode,expect in [('rate','rate-limited'),('offline','unavailable'),('preview','No stable'),('corrupt','Checksum mismatch')]:
                click('check');settle()
                if mode=='corrupt':click('pull');settle()
                assert expect in msg(),msg()
                assert not t.locator('#gh-save').is_visible() and not installs and not checked
            mode='origin-error';click('check');settle();click('pull');settle()
            assert 'HTTP 409' in msg() and 'Origin or boot changed' in msg() and t.locator('#gh-message').is_visible(),msg()
            assert not t.locator('#gh-install').is_visible() and not installs and not checked
            mode='signed';click('check');settle();click('pull');settle()
            assert 'Signed update verified' in msg(),(msg(),problems)
            assert len(checked)==1 and not installs
            t.set_viewport_size({'width':390,'height':850});snap('approved-phone')
            t.once('dialog',lambda d:d.dismiss());click('install');settle();assert not installs
            device['boot']='7'*32
            t.once('dialog',lambda d:d.accept());click('install');settle();assert not installs and 'modem changed' in msg()
            device['boot']='5'*32
            t.set_viewport_size({'width':1240,'height':850});click('check');settle();click('pull');settle();snap('approved')
            t.once('dialog',lambda d:d.accept())
            with t.expect_navigation(timeout=20000):click('install')
            assert installs==[len(app)] and not problems,(installs,problems)
            print('PASS: offline, rate, prerelease, corrupt, cancel, changed boot, signed upload, simulated identity readback;',installs)
            browser.close()
    finally:
        server.shutdown();server.server_close()

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('bundle',type=Path);p.add_argument('--live',type=Path);p.add_argument('--shots',type=Path)
    p.add_argument('--client-app',type=Path,help='Read the embedded updater from this build, not the signed fixture')
    p.add_argument('--matrix',type=Path,help='Replay all locally signed app exports in Chrome')
    p.add_argument('--browser',choices=('chrome','firefox'),default='chrome')
    args=p.parse_args()
    with tempfile.TemporaryDirectory() as tmp:run(args,Path(tmp))
