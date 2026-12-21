"""Use only a temporary signing identity. Reject mismatched release assets."""
import hashlib, tempfile, unittest
from pathlib import Path
from cryptography.hazmat.primitives import hashes
from cryptography.hazmat.primitives.asymmetric import ec, utils
from sign_ota import sign

class Signing(unittest.TestCase):
    def test_binding(self):
        key = ec.generate_private_key(ec.SECP256R1())
        with tempfile.TemporaryDirectory() as root:
            d = Path(root) / 'heltec_v3'
            d.mkdir()
            boot = b'\xe9' + bytes(150)
            app = bytearray(900)
            app[0] = 0xe9
            app[12] = 9
            app[17:19] = bytes.fromhex('ffff')
            app[32:36] = bytes.fromhex('3254cdab')
            app[23] = 1
            app.extend(b'openhop-app:heltec_v3:v1.6.0\0')
            from cryptography.hazmat.primitives import serialization
            pub = key.public_key().public_bytes(serialization.Encoding.X962, serialization.PublicFormat.UncompressedPoint)
            app.extend(pub.hex().encode())
            app.extend(hashlib.sha256(app).digest())
            for name, data in [('firmware.bin',app),('bootloader.bin',boot),('partitions.bin',bytes(3072))]:
                (d / name).write_bytes(data)
            with self.assertRaises(ValueError): sign(d,'v1.6.1',key)
            with self.assertRaises(ValueError): sign(d,'v1.6.0',ec.generate_private_key(ec.SECP256R1()))
            line = sign(d,'v1.6.0',key)
            msg, sig = line.rsplit('|',1)
            self.assertTrue(msg.startswith('OH1|heltec_v3|v1.6.0|9|0|65535|'))
            key.public_key().verify(utils.encode_dss_signature(int(sig[:64],16),int(sig[64:],16)),msg.encode(),ec.ECDSA(hashes.SHA256()))
            (d/'firmware.bin').write_bytes(boot)
            with self.assertRaises(ValueError): sign(d,'v1.6.0',key)

if __name__=='__main__': unittest.main()
