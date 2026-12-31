"""Offline examples for deploy/windows/package.py (#2055). All files are synthetic."""

import hashlib
from pathlib import Path
import re
import secrets
import struct
import sys
import tempfile
import unittest
from unittest import mock
import warnings
import zipfile

REPO = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(REPO / "deploy/windows"), str(REPO / "tools")]
import package
import windows_desktop_ci

FILES = {"subathon_desktop.exe": b"new program", "Qt6Core.dll": b"new Qt", "msvcp140.dll": b"C++",
         "vcruntime140.dll": b"C", "platforms/qwindows.dll": b"window", "tls/qschannelbackend.dll": b"TLS",
         "qml/QtQuick/qmldir": b"module QtQuick\n"}
LIST = list(FILES)
# These never pass, also when the list names them.
FORBIDDEN = ["data/preferences.ini", "Data/x", "libcrypto-3-x64.dll", "libssl-3-x64.dll", "LibSSL-3.dll",
             "tls/qopensslbackend.dll", "tls/qcertonlybackend.dll", "openssl.exe", "misc/qcertonlybackend.dll",
             "tools/OpenSSL.exe", "misc/QCertOnlyBackend.dll"]
# Microsoft's runtime: never in the ZIP, Windows supplies it (#2055, JI = A).
CRT = ["msvcp140.dll", "msvcp140_1.dll", "msvcp140_2.dll", "vcruntime140.dll", "vcruntime140_1.dll"]
# Name in the ZIP and the reviewed file with the same bytes.
TEXTS = {"licences/COPYING": "COPYING", "licences/OFL.txt": "assets/fonts/noto-sans/OFL.txt",
         "licences/LGPL-3.0.txt": "deploy/windows/licences/LGPL-3.0.txt",
         "licences/QtEntryPoint.txt": "deploy/windows/licences/QtEntryPoint.txt",
         "licences/Qt-third-party.txt": "deploy/windows/licences/Qt-third-party.txt"}
QT_HEAD = """\
Qt 6.12.0 for Windows x86-64 (MSVC 2022), build 202609280346, with the source archives
https://download.qt.io/archive/qt/6.12/6.12.0/submodules/qtbase-everywhere-src-6.12.0.tar.xz, 51220268 bytes, SHA-256 a951bd163c7b80fc6b8c88d7668fb56abf91c152373e13c10666763238131307
https://download.qt.io/archive/qt/6.12/6.12.0/submodules/qtdeclarative-everywhere-src-6.12.0.tar.xz, 39221652 bytes, SHA-256 311f3a2603e1973bb59baef9dfa740a376de713157d4782ee043681e889c9260
"""
HELP = """\
Is one of these files missing? Install Microsoft’s free Visual C++ x64 package once and try again. For another missing file, extract the whole ZIP into a new folder.
Fehlt eine dieser Dateien? Installieren Sie einmal das kostenlose Visual C++-Paket für x64 von Microsoft und versuchen Sie es erneut. Fehlt eine andere Datei, entpacken Sie die ganze ZIP-Datei in einen neuen Ordner.
"""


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

    def packed(self, files):
        path = self.root / f"{secrets.token_hex(4)}.zip"
        with zipfile.ZipFile(path, "w") as archive:
            for name, content in files.items():
                archive.writestr(f"Subathon/{name}", content)
        return path

    def test_c1_the_agreed_files(self):
        path = REPO / "deploy/windows/files.txt"
        text = path.read_text(encoding="utf-8")
        names = [line for line in text.splitlines() if not line.startswith("#")]
        self.assertEqual((len(names), len(set(names))), (130, 130))
        # The rest are the 124 names of pull request 1 without CRT, sorted, one per line.
        kept = "".join(f"{name}\n" for name in sorted(set(names) - {"BUILD.txt", *TEXTS}))
        self.assertEqual(hashlib.sha256(kept.encode()).hexdigest(),
                         "61a372d93af4577b090d42889d13bf81a0e15a17e54eff1ef0f106dc330f9b3b")
        self.assertEqual(package.read_list(path), names)
        for name in [*CRT, "MSVCP140.dll", "concrt140.dll", "qml/vcruntime140.dll"]:
            folder = self.tree("lists", {"files.txt": f"{text}{name}\n".encode()})
            self.refuses(name, package.read_list, folder / "files.txt")

    def test_c2_texts(self):
        names, ofl = ["BUILD.txt", *TEXTS], (REPO / TEXTS["licences/OFL.txt"]).read_bytes()
        changed = {**dict.fromkeys(names, b""), "licences/OFL.txt": ofl.replace(b"2022", b"2023", 1)}
        with self.assertRaisesRegex(ValueError, "licences/OFL.txt"):
            package.check_zip(self.packed(changed), names)
        originals = {name: (REPO / source).read_bytes() for name, source in TEXTS.items()}
        package.check_zip(self.packed({"BUILD.txt": b"", **originals}), names)
        for name, content in originals.items():
            self.refuses(f"['{name}']", package.check_zip,
                         self.packed({"BUILD.txt": b"", **originals, name: content[:-1]}), names)

        # The way of the job, with a synthetic program and deployment.
        deployed = {name: FILES[name] for name in LIST[1:] if name not in CRT}
        listed, commit = [LIST[0], *deployed, *names], secrets.token_hex(20)
        program, work, target = self.tree("out", {LIST[0]: b""}) / LIST[0], self.root / "work", self.root / "new"
        work.mkdir()
        with mock.patch.object(package, "check_header") as header, mock.patch.object(
                package.subprocess, "run", lambda command, check: self.tree(work / "Subathon", deployed)):
            package.build(listed, "2026-12-31", self.root / "kit", program, "14.44.35207", commit, work, target)
        header.assert_called_once_with(target / "Subathon" / LIST[0])
        texts = {name: (target / "Subathon" / name).read_bytes() for name in names}
        build = texts.pop("BUILD.txt").decode()
        self.assertEqual(texts, originals)
        for part in ["0.1.0", "Windows x86-64", f"Commit: {commit}\n", "2026-12-31 (UTC)", "14.44.35207", QT_HEAD,
                     f"https://github.com/Kernol12/subathon-bot-ai/tree/{commit}\n", "GPL-3.0-or-later", *TEXTS,
                     "Copyright (C) 2026 Subathon Bot contributors\n", "WITHOUT ANY WARRANTY", "Noto Sans",
                     "".join(f"  {name}\n" for name in CRT), HELP]:
            self.assertIn(part, build)

    def test_c3_runtime_of_windows(self):
        home, system = "D:\\Mein Büro\\Subathon", "C:\\Windows\\System32"
        listed = ["subathon_desktop.exe", "Qt6Core.dll", "platforms/qwindows.dll"]
        local = [f"{home}\\subathon_desktop.exe", f"{home}\\Qt6Core.dll", f"{home}\\platforms\\qwindows.dll"]
        runtime = [f"{system}\\msvcp140.dll", f"{system}\\vcruntime140.dll"]

        def check(modules, names=listed):
            package.check_modules(modules, home, "C:\\Windows", names)

        try:
            check(local + runtime)
            check(local + [f"{system}\\{name}".upper() for name in CRT])
        except ValueError as error:
            self.fail(f"The runtime of Windows is refused: {error}")
        for path in local[1:] + runtime:
            self.refuses(path.rsplit("\\", 1)[1], check, [other for other in local + runtime if other != path])
        for path in [f"{home}\\msvcp140.dll", f"{home}\\vcruntime140_1.dll", "C:\\Windows\\msvcp140.dll",
                     "C:\\Windows\\SysWOW64\\msvcp140_1.dll", f"{system}\\downlevel\\vcruntime140.dll",
                     "C:\\Windows-old\\System32\\msvcp140.dll", "D:\\other\\msvcp140_2.dll", f"{system}\\concrt140.dll",
                     f"{system}\\msvcp140_atomic_wait.dll", f"{system}\\vcruntime140d.dll", f"{system}\\Qt6Gui.dll"]:
            self.refuses(path, check, local + runtime + [path])
        for path in [f"{home}\\msvcp140.dll", "C:\\Windows\\SysWOW64\\msvcp140.dll"]:
            self.refuses(path, check, local + [path, runtime[1]])
        # One listed name binds all five to the folder.
        self.refuses(runtime[1], check, local + [f"{home}\\msvcp140.dll", runtime[1]], listed + ["msvcp140.dll"])

    def test_c6_texts_of_this_qt(self):
        path = REPO / TEXTS["licences/Qt-third-party.txt"]
        self.assertTrue(path.is_file(), f"{path.name} is missing")
        text = path.read_text(encoding="utf-8")
        self.assertEqual(text[:len(QT_HEAD)], QT_HEAD)
        version, build = re.search(r"/(6[.\d]+)-0-(\d+)\{\}-", windows_desktop_ci.QT_URL).groups()
        pinned = f"Qt {version} for Windows x86-64 (MSVC 2022), build {build}, with the source archives\n"
        self.assertTrue(text.startswith(pinned), f"Check the texts again for {version}, build {build}")
        self.assertFalse(text.replace(build, "202609280347").startswith(pinned))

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
                     f"{system}\\libssl-3-x64.dll", f"{system}\\qschannelbackend.dll",
                     f"{system}\\openssl.exe", f"{system}\\qcertonlybackend.dll",
                     f"{system}\\OpenSSL.exe", f"{system}\\QCertOnlyBackend.dll"]:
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
