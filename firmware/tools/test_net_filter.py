#!/usr/bin/env python3
"""Check production IPv4 admission against an independent CIDR oracle.

Requires a C++17 compiler. Only the Arduino IPAddress boundary is replaced;
the firmware's real net_filter.h is compiled and called for every case.
"""
import ctypes
import ipaddress
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
ALLOWED = tuple(ipaddress.IPv4Network(cidr) for cidr in (
    "10.0.0.0/8", "172.16.0.0/12", "192.168.0.0/16",
    "169.254.0.0/16", "127.0.0.0/8", "100.64.0.0/10",
))


class NetFilterTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp = tempfile.TemporaryDirectory(prefix="openhop-net-filter-")
        cls.addClassCleanup(cls.temp.cleanup)
        work = Path(cls.temp.name)
        (work / "IPAddress.h").write_text(
            "#pragma once\n#include <cstdint>\n"
            "class IPAddress { uint8_t octets[4]; public:\n"
            "IPAddress(uint8_t a,uint8_t b,uint8_t c,uint8_t d):octets{a,b,c,d}{}\n"
            "uint8_t operator[](unsigned i) const {return octets[i];}\n};\n"
        )
        (work / "filter.cpp").write_text(
            '#include "net_filter.h"\n'
            'extern "C" bool admit(uint8_t a,uint8_t b,uint8_t c,uint8_t d) {\n'
            'return isLanAddress(IPAddress(a,b,c,d));\n}\n'
        )
        library = work / "filter.so"
        subprocess.run([
            "g++", "-std=c++17", "-Wall", "-Wextra", "-Werror", "-O2",
            "-shared", "-fPIC", "-I" + str(work), "-I" + str(ROOT / "include"),
            str(work / "filter.cpp"), "-o", str(library),
        ], check=True)
        cls.library = ctypes.CDLL(str(library))
        cls.admit = cls.library.admit
        cls.admit.argtypes = [ctypes.c_uint8] * 4
        cls.admit.restype = ctypes.c_bool

    def allowed(self, address):
        return self.admit(*ipaddress.IPv4Address(address).packed)

    def test_tailscale_cgnat_range_is_allowed(self):
        for address in ("100.64.0.0", "100.64.0.1", "100.100.100.1",
                        "100.127.255.254", "100.127.255.255"):
            with self.subTest(address=address):
                self.assertTrue(self.allowed(address), address)

    def test_other_100_addresses_stay_blocked(self):
        for address in ("100.0.0.0", "100.63.255.255", "100.128.0.0", "100.255.255.255"):
            with self.subTest(address=address):
                self.assertFalse(self.allowed(address), address)

    def test_existing_allowed_ranges_are_preserved(self):
        for network in ALLOWED[:-1]:
            for address in (network.network_address, network.network_address + 1,
                            network.broadcast_address - 1, network.broadcast_address):
                with self.subTest(address=str(address)):
                    self.assertTrue(self.allowed(address), str(address))

    def test_public_and_other_special_use_addresses_stay_blocked(self):
        for address in ("0.0.0.0", "1.1.1.1", "8.8.8.8", "9.255.255.255",
                        "11.0.0.0", "126.255.255.255", "128.0.0.0", "169.253.255.255",
                        "169.255.0.0", "172.15.255.255", "172.32.0.0", "192.167.255.255",
                        "192.169.0.0", "198.18.0.1", "224.0.0.1", "255.255.255.255"):
            with self.subTest(address=address):
                self.assertFalse(self.allowed(address), address)

    def test_all_first_two_octets_match_independent_cidr_oracle(self):
        checked = 0
        for prefix in range(65536):
            for tail in (0, 1, 32768, 65535):
                address = ipaddress.IPv4Address((prefix << 16) | tail)
                expected = any(address in network for network in ALLOWED)
                self.assertEqual(self.allowed(address), expected, str(address))
                checked += 1
        print(f"Exhaustive prefix/tail checks: {checked}", flush=True)


if __name__ == "__main__":
    unittest.main(verbosity=2)
