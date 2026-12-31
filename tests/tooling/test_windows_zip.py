"""Offline examples for deploy/windows/package.py (#2055). All files are synthetic."""

from pathlib import Path
import re
import secrets
import struct
import sys
import tempfile
import unittest
import warnings
import zipfile

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "deploy/windows"))
import package

FILES = {"subathon_desktop.exe": b"new program", "Qt6Core.dll": b"new Qt", "msvcp140.dll": b"C++",
         "vcruntime140.dll": b"C", "platforms/qwindows.dll": b"window", "tls/qschannelbackend.dll": b"TLS",
         "qml/QtQuick/qmldir": b"module QtQuick\n"}
LIST = list(FILES)
# These never pass, also when the list names them.
FORBIDDEN = ["data/preferences.ini", "Data/x", "libcrypto-3-x64.dll", "libssl-3-x64.dll", "LibSSL-3.dll",
             "tls/qopensslbackend.dll", "tls/qcertonlybackend.dll"]


class WindowsZip(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.root = Path(folder.name)

    def tree(self, name, files):
        for path, content in files.items():
            target = self.root / name / path
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(content)
        return self.root / name

    def refuses(self, name, check, *args):
        """The check refuses these arguments and its message has the name that is wrong."""
        with self.subTest(name=name, check=check.__name__), \
                self.assertRaisesRegex(ValueError, re.escape(name)):
            check(*args)

    def test_z1_builds_and_replaces(self):
        commit = secrets.token_hex(20)
        package.write_zip(self.tree("new", FILES), LIST, commit, self.root)
        expected = self.root / f"Subathon-0.1.0-windows-x86_64-{commit[:12]}.zip"
        self.assertEqual(list(self.root.glob("*.zip")), [expected])
        kept = {"data/preferences.ini": b"[choices]\nlanguage=de\n"}
        old = self.tree("Subathon", {**kept, "Qt6Core.dll": b"old Qt"})
        with zipfile.ZipFile(expected) as archive:
            self.assertCountEqual([(name, archive.read(name)) for name in archive.namelist()],
                                  [(f"Subathon/{name}", content) for name, content in FILES.items()])
            archive.extractall(self.root)
        self.assertEqual({path.relative_to(old).as_posix(): path.read_bytes()
                          for path in old.rglob("*") if path.is_file()}, {**FILES, **kept})

    def test_z3_refuses_a_wrong_list(self):
        def packed(names):
            path = self.root / f"{secrets.token_hex(4)}.zip"
            with zipfile.ZipFile(path, "w") as archive, warnings.catch_warnings():
                warnings.simplefilter("ignore")  # A repeated name is one of the examples.
                for name in names:
                    archive.writestr(name, b"")
            return path

        members = [f"Subathon/{name}" for name in LIST]
        package.check_folder(self.tree("good", FILES), LIST)
        package.check_zip(packed(members), LIST)
        lost, moved = "Qt6Core.dll", "qt6core.dll"
        changes = [(lost, [name for name in LIST if name != lost], LIST),
                   (moved, [moved if name == lost else name for name in LIST], LIST)]
        changes += [(name, LIST + [name], LIST) for name in ["readme.txt", *FORBIDDEN]]
        changes += [(name, LIST + [name], LIST + [name]) for name in FORBIDDEN]
        for number, (name, names, listed) in enumerate(changes):
            self.refuses(name, package.check_folder, self.tree(f"bad{number}", dict.fromkeys(names, b"")), listed)
            self.refuses(name, package.check_zip, packed(f"Subathon/{entry}" for entry in names), listed)
        for name in ["Other/Qt6Core.dll", "Qt6Core.dll", "Subathon/Qt6Core.dll", "Subathon/data/",
                     "Subathon/../Qt6Core.dll", "/Subathon/Qt6Core.dll"]:
            self.refuses(name.removeprefix("Subathon/"), package.check_zip, packed(members + [name]), LIST)
        for name in ["Qt6Core.dll", "qt6core.dll", "../Qt6Core.dll", "/Qt6Core.dll", "C:/Qt6Core.dll"]:
            self.refuses(name, package.check_zip, packed(members + [f"Subathon/{name}"]), LIST + [name])

    def test_z4_refuses_outside_libraries(self):
        home, system = "D:\\a\\_temp\\Mein Büro\\Subathon", "C:\\Windows\\System32"
        local = [f"{home}\\{name}" for name in ["subathon_desktop.exe", "Qt6Core.dll", "msvcp140.dll",
                                                "vcruntime140.dll", "platforms\\qwindows.dll"]]
        good = local + ["C:\\WINDOWS\\SYSTEM32\\ntdll.dll"]

        def check(modules):
            package.check_modules(modules, home, "C:\\Windows", LIST)

        check(good)
        check([path.upper() for path in good] + [f"{home}\\tls\\qschannelbackend.dll"])
        for path in local[1:]:
            name = path.rsplit("\\", 1)[1]
            rest = [other for other in good if other != path]
            self.refuses(name, check, rest)
            self.refuses(name, check, rest + [f"{system}\\{name}"])
        for path in [f"{home}-old\\helper.dll", f"{home}\\..\\helper.dll", f"{home}\\helper.dll",
                     "C:\\Windows-old\\helper.dll", "C:\\Windows\\..\\helper.dll", "helper.dll",
                     "D:\\a\\_temp\\qt\\bin\\Qt6Gui.dll", f"{system}\\Qt6Gui.dll", f"{system}\\qwindows.dll",
                     f"{system}\\MSVCP140_1.dll", f"{system}\\concrt140.dll", f"{system}\\libcrypto-3-x64.dll",
                     f"{system}\\libssl-3-x64.dll", f"{system}\\qschannelbackend.dll"]:
            self.refuses(path, check, good + [path])

    def test_header_refuses_a_console(self):
        def program(subsystem):
            data = bytearray(0x80 + 24 + 70)
            data[:2], data[0x80:0x84] = b"MZ", b"PE\0\0"
            struct.pack_into("<I", data, 0x3C, 0x80)
            struct.pack_into("<H", data, 0x80 + 24, 0x20B)
            struct.pack_into("<H", data, 0x80 + 24 + 68, subsystem)
            return bytes(data)

        for name, data in [("gui.exe", program(2)), ("console.exe", program(3)), ("empty.exe", b""),
                           ("short.exe", program(2)[:-1]), ("pointer.exe", program(2)[:0x3E])]:
            path = self.tree("headers", {name: data}) / name
            if name == "gui.exe":
                package.check_header(path)
            else:
                self.refuses(name, package.check_header, path)


if __name__ == "__main__":
    unittest.main()
