// All remote content is data. Only the authenticated modem can approve a release.
(() => {
  'use strict';
  const el = id => document.getElementById(id);
  const restart = el('restart');
  const check = el('gh-check'), pull = el('gh-pull'), save = el('gh-save');
  const install = el('gh-install'), notes = el('gh-notes'), manual = el('gh-manual');
  const repo = 'openhop-dev/openhop_modem', api = 'https://api.github.com/repos/' + repo;
  const stable = /^v(0|[1-9]\d{0,7})\.(0|[1-9]\d{0,7})\.(0|[1-9]\d{0,7})$/;
  const digest = /^[a-f0-9]{64}$/;
  let candidate, busy = false, url;
  function require(ok, reason) { if (!ok) throw Error(reason); }
  function message(text) { el('gh-message').textContent = text; }
  function reset() {
    if (url) URL.revokeObjectURL(url);
    url = candidate = null;
    save.hidden = pull.hidden = notes.hidden = install.hidden = true;
    el('gh-name').textContent = '';
  }
  function lock(value) {
    busy = value;
    check.disabled = pull.disabled = install.disabled = value;
    manual.disabled = value;
    if (restart) restart.disabled = value;
  }
  async function action(fn) {
    if (busy) return;
    lock(true);
    try { await fn(); }
    catch (e) {
      reset();
      message(e.name === 'AbortError' ? 'Request timed out. Try again.' : e.name === 'TypeError' ?
        'Connection unavailable. Check the browser network or upload a local file.' : e.message);
    } finally { lock(false); }
  }
  function compare(a, b) {
    const x = stable.exec(a), y = stable.exec(b);
    require(x && y, 'Not a stable release. Use a local file.');
    for (let i=1; i<=3; i++) if (+x[i] !== +y[i]) return +x[i] - +y[i];
    return 0;
  }
  // Bound decoded bytes, including error responses. No local credentials, tokens,
  // IP, hostname or referrer are forwarded to GitHub. Never follow redirects.
  async function request(path, limit, options = {}, timeout = 18000) {
    const local = path.startsWith('/api/ota');
    const controller = new AbortController();
    const timer = setTimeout(() => controller.abort(), timeout);
    try {
      const r = await fetch(path, {...options, credentials:local ? 'same-origin':'omit',
        // Firefox can send Origin: null on POST with no-referrer. Keep the local
        // origin check intact and never send a referrer to external hosts.
        mode:local ? 'same-origin':'cors', cache:'no-store',
        referrerPolicy:local ? 'same-origin':'no-referrer',
        redirect:'error', signal:controller.signal});
      if (!local && [403,429].includes(r.status)) throw Error('GitHub refused or rate-limited the check. Try later.');
      if (!local && !r.ok) throw Error('Release unavailable (HTTP ' + r.status + '). Try later.');
      const chunks = [], reader = r.body.getReader();
      let n=0;
      for (;;) {
        const {done,value} = await reader.read();
        if (done) break;
        n+=value.length;
        if (n>limit) { await reader.cancel(); throw Error('Unexpected response size.'); }
        chunks.push(value);
      }
      const b = new Blob(chunks);
      if (!r.ok) {
        if (r.status===401) throw Error('Reload and sign in again.');
        const why=(await b.text()).trim().slice(0,120);
        throw Error('Modem: HTTP '+r.status+(why?' · '+why:''));
      }
      return b;
    } finally {clearTimeout(timer);}
  }
  async function json(path, max=16384) { return JSON.parse(await (await request(path,max)).text()); }
  async function device() {
    const d = await json('/api/ota',2048);
    require(/^[a-z0-9_]{1,48}$/.test(d.env) && stable.test(d.version) && d.identity==='openhop-app:'+d.env+':'+d.version &&
      /^[a-f0-9]{32}$/.test(d.boot) && digest.test(d.elf) && [9,13,18].includes(d.chip) &&
      [d.room,d.slot,d.revision].every(Number.isSafeInteger) && d.room>0 && d.room<=16777216 && d.revision>=0,
      'Unknown modem build or no inactive OTA slot.');
    return d;
  }
  function headers(c) {return {'X-OpenHop-Manifest':c.record,'X-OpenHop-Boot':c.d.boot};}
  async function unchanged(c) {
    const now = await device();
    require(['env','version','chip','revision','room','slot','boot','elf','trusted'].every(k=>now[k]===c.d[k]),
      'The modem changed. Reload before updating.');
  }
  async function discover() {
    reset(); message('Reading modem and latest stable release…');
    const d = await device();
    el('gh-build').textContent = d.env + ' · ' + d.version;
    const r = await json(api + '/releases/latest',524288), tag=r.tag_name;
    require(r.draft===false && r.prerelease===false && typeof tag==='string' && stable.test(tag), 'No stable release identified.');
    const diff = compare(tag,d.version);
    notes.href = 'https://github.com/' + repo + '/releases/tag/' + tag; notes.hidden=false;
    if (diff<0) return message('Installed build is newer than '+tag+'. No downgrade offered.');
    const stem='openhop-modem-'+d.env+'-'+tag, file=stem+'-ota.bin';
    const match = name => r.assets.filter(a=>a.name===name && a.state==='uploaded' && Number.isSafeInteger(a.size) && a.size>0);
    const direct=match(file);
    require(direct.length<=1 && match(stem+'.zip').length===1, 'No exact package for this build. Publication may still be in progress.');
    const ref = await json(api+'/git/ref/tags/'+tag);
    let obj=ref.object;
    if (obj?.type==='tag' && /^[a-f0-9]{40}$/.test(obj.sha)) obj=(await json(api+'/git/tags/'+obj.sha,65536)).object;
    require(ref.ref==='refs/tags/'+tag && obj?.type==='commit' && /^[a-f0-9]{40}$/.test(obj.sha), 'Cannot resolve release commit.');
    const base='https://raw.githubusercontent.com/'+repo+'/'+obj.sha+'/firmware/'+d.env+'/';
    const lines=(await (await request(base+'SHA256SUMS.txt',16384)).text()).split(/\r?\n/);
    function sum(name) {
      const a=lines.filter(s=>s.slice(64)==='  '+name);
      require(a.length===1 && digest.test(a[0].slice(0,64)), 'Missing or duplicate checksum: '+name);
      return a[0].slice(0,64);
    }
    async function checked(name,limit) {
      const b=await request(base+name,limit);
      require(sha256(await b.arrayBuffer())===sum(name), 'Checksum mismatch: '+name);
      return b;
    }
    const sha=sum('firmware.bin');
    if (direct.length) require(direct[0].size<=d.room && (!direct[0].digest || direct[0].digest==='sha256:'+sha),'Release asset differs from tagged application.');
    if (d.chip===18) {
      const meta=JSON.parse(await (await checked('firmware.json',65536)).text());
      const s=meta.silicon, part=meta.parts['firmware.bin'], ct=meta.update_contract;
      const board=d.env.replace(/_v3$/,''), v3=d.env.endsWith('_v3') || d.env==='ethermesh_duo';
      require(meta.schema_version===1 && meta.environment===d.env && meta.chip_family==='ESP32-P4' &&
        meta.board_id===board && s.board_id===board && ct.board_id===board && ct.silicon_profile===s.profile &&
        s.profile===(v3?'v3':'pre_v3') && s.min_revision===(v3?301:1) && s.max_revision===(v3?399:199) &&
        d.revision>=s.min_revision && d.revision<=s.max_revision && part.offset===65536 && part.sha256===sha &&
        part.size<=d.room && part.image_header.chip_id===18 && ct.bootloader_sha256===sum('bootloader.bin') &&
        ct.partitions_sha256===sum('partitions.bin'), 'P4 profile or layout mismatch.');
    } else {
      const meta=JSON.parse(await (await checked('manifest.json',32768)).text());
      require(meta.version===tag+'-'+d.env && meta.builds.length===1 && meta.builds[0].chipFamily===(d.chip===9?'ESP32-S3':'ESP32-C6') &&
        meta.builds[0].parts.some(a=>a.path==='firmware.bin' && a.offset===65536),'Application target mismatch.');
    }
    let record='', size=direct[0]?.size;
    if (lines.some(s=>s.endsWith('  ota.txt'))) {
      record=(await (await checked('ota.txt',513)).text()).trim();
      const f=record.split('|');
      require(f.length===13 && f[0]==='OH1' && f[1]===d.env && f[2]===tag && +f[3]===d.chip &&
        +f[4]<=d.revision && +f[5]>=d.revision && f[7]===sum('bootloader.bin') && f[9]===sum('partitions.bin') &&
        Number.isSafeInteger(+f[10]) && +f[10]>=256 && +f[10]<=d.room && (!size||size===+f[10]) &&
        f[11]===sha && /^[a-f0-9]{128}$/.test(f[12]),'Invalid signed metadata.');
      size=+f[10];
    }
    candidate={d,tag,diff,sha,file,record,checked,size};
    el('gh-name').textContent=file;
    message(!diff ? 'Up to date · '+tag : 'Update available · '+d.version+' → '+tag+(!record?' · Unsigned release: download only.':!d.trusted?' · No trusted release key: download only.':''));
    pull.hidden=false;
  }
  async function download() {
    const c=candidate;
    message('Fetching the application and checking SHA-256…');
    const blob=await c.checked('firmware.bin',c.size||c.d.room);
    const bytes=new Uint8Array(await blob.arrayBuffer()), view=new DataView(bytes.buffer);
    require(bytes.length>=256 && (!c.size || bytes.length===c.size) && bytes[0]===233 && view.getUint16(12,true)===c.d.chip &&
      view.getUint32(32,true)===0xabcd5432 && bytes[23]===1 && sha256(bytes.subarray(0,-32))===Array.from(bytes.slice(-32),hex).join(''),
      'Invalid app-only ESP image or embedded digest.');
    c.elf=Array.from(bytes.slice(176,208),hex).join('');
    c.blob=blob; pull.hidden=true;
    url=URL.createObjectURL(blob);save.href=url;save.download=c.file;save.hidden=false;
    if (!c.diff || !c.record || !c.d.trusted) return message('SHA-256 matched. '+(!c.diff?'Already current.':'No trusted release signature. Download only.'));
    await unchanged(c);
    const result=await request('/api/ota/check',512,{method:'POST',headers:headers(c)});
    require(await result.text()==='verified','Modem did not approve the release.');
    install.hidden=false; message('Signed update verified · '+c.d.version+' → '+c.tag+'. Installation restarts the modem and disconnects clients.');
  }
  const hex = n => n.toString(16).padStart(2,'0');
  async function apply() {
    const c=candidate;
    if (!c?.blob || !c.record || install.hidden || !confirm('Install '+c.file+' and restart this modem? Connected clients will disconnect. Keep power on.')) return;
    await unchanged(c);
    const form=new FormData();form.append('firmware',c.blob,c.file);
    install.hidden=true;
    message('Uploading verified application. Do not disconnect power.');
    let acknowledged=false;
    try {
      const r=await request('/api/ota/install',512,{method:'POST',headers:headers(c),body:form},120000);
      acknowledged=(await r.text())==='rebooting';
    } catch(e) {
      if (e.message.startsWith('Modem:') || e.message.startsWith('Reload')) throw e;
    }
    message((acknowledged?'Upload accepted.':'Upload response lost.')+' Checking the running image…');
    // Read only after the first POST. Never replay a potentially completed upload.
    const until=Date.now()+100000;
    while(Date.now()<until) {
      await new Promise(resolve=>setTimeout(resolve,3000));
      let now;
      try { now=await device(); } catch {continue;}
      if (now.boot===c.d.boot) continue;
      require(now.env===c.d.env && now.version===c.tag && now.slot!==c.d.slot && now.elf===c.elf,
        'Modem restarted on an unexpected image. Check device status before retrying.');
      reset();message('Running '+now.version+' confirmed. Refreshing…');location.replace('/');return;
    }
    throw Error('Running firmware unconfirmed. Check modem status before retrying.');
  }
  // Enhance the native LAN form only while this script runs. Keep the file
  // enabled for multipart submission and leave the no-script path usable.
  const picker = manual.querySelector('input[type=file]');
  const upload = manual.querySelector('button[type=submit]');
  const selection = () => { upload.disabled = !picker.files.length; };
  picker.addEventListener('change', selection);
  window.addEventListener('pageshow', selection);
  selection();
  manual.form.addEventListener('submit', event => {
    if (busy || !picker.files.length || !confirm('Upload ' + picker.files[0].name +
      ' and restart this modem? This local upload does not check a release signature. Clients will disconnect.')) {
      event.preventDefault();
      return;
    }
    busy = check.disabled = pull.disabled = install.disabled = upload.disabled = true;
    if (restart) restart.disabled = true;
    message('Uploading local firmware. Keep power connected.');
  });
  window.addEventListener('pageshow', event => {
    if (event.persisted) { reset(); lock(false); selection(); message('Check for updates again before installing.'); }
  });
  check.disabled=false;
  check.onclick=()=>action(discover);
  pull.onclick=()=>action(download);
  install.onclick=()=>action(apply);
})();
