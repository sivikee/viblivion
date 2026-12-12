# Tests OblivionLauncher64 (src/Launcher): Install from GOG against a stand-in innoextract that lays files out as
# GOG's Oblivion installer does (Data/ at the root, __support/1 and 2, tmp/, commonappdata/), the window drawn with
# the original launcher's art from a stand-in OblivionLauncher.exe (and the dialog before the game is installed), and that package_release.py ships the binary.
#
#   python3 -I toolchain/tests/launcher_test.py [-v]      LAUNCHER=path/to/OblivionLauncher64 (default build/launcher)
#
# With GOG_TEST_REAL_INNOEXTRACT=1 it also checks that the innoextract on PATH is 1.8 or newer.
import os, re, shutil, struct, subprocess, sys, tarfile, tempfile, unittest

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
LAUNCHER = os.path.abspath(os.environ.get('LAUNCHER') or os.path.join(ROOT, 'build', 'launcher', 'OblivionLauncher64'))
NAME = 'setup_the_elder_scrolls_iv_oblivion_goty_deluxe_1.2.0416_gog_v4_(95015)'
REQUIRED = ('Oblivion.esm', 'Oblivion - Meshes.bsa', 'Oblivion - Textures - Compressed.bsa', 'Oblivion - Sounds.bsa',
            'Oblivion - Voices1.bsa', 'Oblivion - Misc.bsa', 'DLCShiveringIsles.esp', 'Knights.esp')
GAME = ['Data/' + f for f in REQUIRED] + ['Oblivion.exe', 'Oblivion_default.ini', 'Data/Music/Explore/a.mp3']
SUPPORT = ['__support/1/Oblivion.ini', '__support/2/Plugins.txt']
OTHER = ['__redist/DirectX/x.cab', 'app/goggame-1458058109.ico', 'commonappdata/GOG.com/uninstall.dll', 'tmp/a.dll']
# Stands in for innoextract: --version, --list (with sizes), --test, and extraction into --output-dir (-I filters).
FAKE = r'''#!PYTHON
import os, sys, time
a = sys.argv[1:]
files = FILES
if '--version' in a:
    print('innoextract 1.9 + fake'); sys.exit(0)
if os.environ.get('FAKE_FAIL'):
    print('Not a supported Inno Setup installer!'); sys.exit(1)
include = [a[i + 1] for i, x in enumerate(a) if x == '-I']
for f in files:
    if include and not any(f.lower().startswith(i.lower()) for i in include):
        continue
    print(' - "%s" [en-US] (1 KiB)' % f if '--list' in a else ' - "%s"' % f, flush=True)
    if '--output-dir' in a:
        p = os.path.join(a[a.index('--output-dir') + 1], f)
        os.makedirs(os.path.dirname(p), exist_ok=True)
        with open(p, 'w') as out:
            out.write('new ' + f)
print('Done.')
'''


def write(path, data, mode='w'):
    os.makedirs(os.path.dirname(path) or '.', exist_ok=True)
    with open(path, mode) as f:
        f.write(data)


def read(path, mode='r'):
    with open(path, mode) as f:
        return f.read()


class Base(unittest.TestCase):
    def setUp(self):
        self.assertTrue(os.access(LAUNCHER, os.X_OK), f'build OblivionLauncher64 first ({LAUNCHER})')
        self.tmp = tempfile.mkdtemp(prefix='launcher-test-')
        self.dl = os.path.join(self.tmp, 'dl')
        self.exe = os.path.join(self.dl, NAME + '.exe')
        for p, data in ((self.exe, 'MZ'), (self.bin(1), 'part'), (self.bin(2), 'part')):
            write(p, data)
        bindir = os.path.join(self.tmp, 'bin')
        write(os.path.join(bindir, 'innoextract'),
              FAKE.replace('PYTHON', sys.executable).replace('FILES', repr(GAME + SUPPORT + OTHER)))
        os.chmod(os.path.join(bindir, 'innoextract'), 0o755)
        home = os.path.join(self.tmp, 'home')   # no older build's folder, no TES4_USER_DIR
        self.env = dict(os.environ, PATH=bindir + os.pathsep + os.environ.get('PATH', ''), HOME=home,
                        XDG_DATA_HOME=home)
        self.env.pop('TES4_USER_DIR', None)
        self.dest = os.path.join(self.tmp, 'Oblivion')

    def tearDown(self):
        shutil.rmtree(self.tmp, ignore_errors=True)

    def bin(self, n):
        return os.path.join(self.dl, f'{NAME}-{n}.bin')

    def run_launcher(self, *args, env=None):
        return subprocess.run([LAUNCHER, *args], capture_output=True, text=True, env=env or self.env, timeout=120)

    def install(self, *extra, env=None):
        return self.run_launcher('--install', self.exe, '--dest', self.dest, *extra, env=env)


class Parts(Base):
    def test_finds_the_parts(self):
        r = self.run_launcher('--parts', self.exe)
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertIn('2 data parts found beside it', r.stdout)

    def test_a_bin_leads_to_its_exe(self):
        self.assertEqual(self.run_launcher('--parts', self.bin(2)).returncode, 0)

    def test_no_parts(self):
        os.remove(self.bin(1))
        os.remove(self.bin(2))
        r = self.run_launcher('--parts', self.exe)
        self.assertEqual(r.returncode, 1)
        self.assertRegex(r.stderr, r'No .*-1\.bin beside')

    def test_gap(self):
        os.remove(self.bin(1))
        self.assertRegex(self.run_launcher('--parts', self.exe).stderr, r'Missing .*\(95015\)-1\.bin')

    def test_empty_part(self):
        write(self.bin(2), '')
        self.assertIn('is empty', self.run_launcher('--parts', self.exe).stderr)

    def test_not_an_exe(self):
        other = os.path.join(self.dl, 'readme.txt')
        write(other, 'x')
        self.assertIn('not an installer', self.run_launcher('--parts', other).stderr)

    @unittest.skipIf(any(os.access(os.path.join(d, 'innoextract'), os.X_OK)
                         for d in ('/opt/homebrew/bin', '/usr/local/bin')), 'a real innoextract is installed')
    def test_no_innoextract(self):
        empty = os.path.join(self.tmp, 'empty')   # the launcher needs nothing else from PATH
        os.makedirs(empty)
        r = self.install(env=dict(self.env, PATH=empty))
        self.assertEqual(r.returncode, 1)
        self.assertIn('innoextract was not found', r.stderr)


class Install(Base):
    def test_installs_the_game(self):
        r = self.install()
        self.assertEqual(r.returncode, 0, r.stderr)
        for f in GAME:
            self.assertTrue(os.path.isfile(os.path.join(self.dest, f)), f)
        for f in ('__support', '__redist', 'app', 'commonappdata', 'tmp'):
            self.assertFalse(os.path.exists(os.path.join(self.dest, f)), f)
        self.assertEqual([f for f in os.listdir(self.dest) if f.startswith('.viblivion-gog-')], [])
        # GOG's __support files go where the port reads them for a game folder.
        self.assertTrue(os.path.isfile(os.path.join(self.dest, 'My Games', 'Oblivion', 'Oblivion.ini')))
        self.assertTrue(os.path.isfile(os.path.join(self.dest, 'Local', 'Oblivion', 'Plugins.txt')))

    def test_keeps_existing_files_unless_forced(self):
        mine = os.path.join(self.dest, 'data', 'Oblivion.esm')   # another case on a case-sensitive file system
        write(mine, 'mine')
        plugins = os.path.join(self.dest, 'Local', 'Oblivion', 'Plugins.txt')
        write(plugins, 'my mods')
        r = self.install()
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertEqual(read(mine), 'mine')
        self.assertNotIn('Data', os.listdir(self.dest))   # merged into data, not beside it
        self.assertIn('kept 1 already there', r.stdout)
        self.assertEqual(self.install('--force').returncode, 0)
        self.assertEqual(read(mine), 'new Data/Oblivion.esm')
        self.assertEqual(read(plugins), 'my mods')   # the player's load order, even with --force

    def test_tes4_user_dir(self):
        user = os.path.join(self.tmp, 'user')
        self.assertEqual(self.install(env=dict(self.env, TES4_USER_DIR=user)).returncode, 0)
        self.assertTrue(os.path.isfile(os.path.join(user, 'Local', 'Oblivion', 'Plugins.txt')))

    def test_innoextract_failure_leaves_nothing(self):
        r = self.install(env=dict(self.env, FAKE_FAIL='1'))
        self.assertEqual(r.returncode, 1)
        self.assertIn('Not a supported Inno Setup installer', r.stderr)
        self.assertEqual(os.listdir(self.dest), [])

    def test_check(self):
        r = self.run_launcher('--check', self.exe)
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertIn(f'Every one of its {len(GAME + SUPPORT + OTHER)} files matches its checksum', r.stdout)


# --- A stand-in OblivionLauncher.exe: a PE file with the bitmap resources the launcher reads ---------------------

BACK = (200, 180, 140)   # background colour (RGB)
INK = (20, 10, 5)


def dib(w, h, pixel):
    """A 24-bit BITMAPINFOHEADER bitmap, bottom-up; pixel(x, y) gives RGB with y from the top."""
    stride = (w * 3 + 3) & ~3
    rows = []
    for y in range(h - 1, -1, -1):
        row = b''.join(bytes((b, g, r)) for r, g, b in (pixel(x, y) for x in range(w)))
        rows.append(row + b'\0' * (stride - len(row)))
    return struct.pack('<IiiHHIIiiII', 40, w, h, 1, 24, 0, stride * h, 2835, 2835, 0, 0) + b''.join(rows)


def stand_in_launcher_exe(path):
    def button(x, y):   # parchment like the background at its original spot, with a dark bar as the lettering
        return INK if 100 <= x < 150 and 12 <= y < 28 else BACK
    bitmaps = {257: dib(640, 480, lambda x, y: BACK)}
    for i in (273, 274, 275, 266, 267, 268):
        bitmaps[i] = dib(250, 40, button)
    # .rsrc layout: root (type 2) -> id directory -> one language each -> data entries -> bitmap data.
    ids = sorted(bitmaps)
    root = struct.pack('<IIHHHH', 0, 0, 0, 0, 0, 1) + struct.pack('<II', 2, 0x80000000 | 24)
    id_dir_size = 16 + 8 * len(ids)
    lang_base = 24 + id_dir_size
    id_dir = struct.pack('<IIHHHH', 0, 0, 0, 0, 0, len(ids))
    langs, entries, blobs = b'', b'', b''
    entry_base = lang_base + 24 * len(ids)
    blob_base = entry_base + 16 * len(ids)
    rva = 0x1000
    for n, i in enumerate(ids):
        id_dir += struct.pack('<II', i, 0x80000000 | (lang_base + 24 * n))
        langs += struct.pack('<IIHHHH', 0, 0, 0, 0, 0, 1) + struct.pack('<II', 1033, entry_base + 16 * n)
        entries += struct.pack('<IIII', rva + blob_base + len(blobs), len(bitmaps[i]), 0, 0)
        blobs += bitmaps[i] + b'\0' * (-len(bitmaps[i]) % 4)
    rsrc = root + id_dir + langs + entries + blobs
    pe = 0x80
    opt = struct.pack('<HBBIIIIII', 0x10b, 0, 0, 0, 0, 0, 0x1000, 0, 0x400000) + b'\0' * (96 - 28)
    dirs = b''.join(struct.pack('<II', rva if d == 2 else 0, len(rsrc) if d == 2 else 0) for d in range(16))
    header = struct.pack('<4sHHIIIHH', b'PE\0\0', 0x14c, 1, 0, 0, 0, len(opt + dirs), 0x102) + opt + dirs
    section = struct.pack('<8sIIIIIIHHI', b'.rsrc', len(rsrc), rva, len(rsrc), 0x200, 0, 0, 0, 0, 0x40000040)
    image = bytearray(b'MZ' + b'\0' * 0x3a + struct.pack('<I', pe))
    image += b'\0' * (pe - len(image)) + header + section
    image += b'\0' * (0x200 - len(image)) + rsrc
    write(path, bytes(image), 'wb')


def bmp_pixel(data, x, y):
    off, w, h, bpp = struct.unpack_from('<I', data, 10)[0], *struct.unpack_from('<iiH', data, 18)[:2], \
        struct.unpack_from('<H', data, 28)[0]
    stride = (w * bpp // 8 + 3) & ~3
    row = (h - 1 - y) if h > 0 else y
    o = off + row * stride + x * bpp // 8
    if bpp == 32:   # SDL saves RGBA32 surfaces with BI_BITFIELDS masks; read them
        masks = struct.unpack_from('<IIII', data, 54)
        v = struct.unpack_from('<I', data, o)[0]
        return tuple((v & m) >> ((m & -m).bit_length() - 1) for m in masks[:3])
    return data[o + 2], data[o + 1], data[o]


class Window(Base):
    def render(self, folder, size=(640, 480)):
        shutil.copy2(LAUNCHER, folder)
        out = os.path.join(folder, 'out.bmp')
        r = subprocess.run([os.path.join(folder, 'OblivionLauncher64'), '--render', out], capture_output=True, text=True,
                           env=dict(self.env, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy'), timeout=60)
        self.assertEqual(r.returncode, 0, r.stderr)
        data = read(out, 'rb')
        self.assertEqual(struct.unpack_from('<ii', data, 18), size)
        return data

    def test_dialog_before_the_game(self):
        folder = os.path.join(self.tmp, 'plain')
        os.makedirs(folder)
        data = self.render(folder, (460, 200))   # Install from GOG and Exit, without the original's art
        self.assertEqual(bmp_pixel(data, 0, 0), (81, 45, 23))        # its edge
        self.assertEqual(bmp_pixel(data, 8, 190), (233, 215, 179))   # parchment

    def test_original_art(self):
        folder = os.path.join(self.tmp, 'art')
        stand_in_launcher_exe(os.path.join(folder, 'OblivionLauncher.exe'))
        data = self.render(folder)
        self.assertEqual(bmp_pixel(data, 20, 20), BACK)                        # the background bitmap
        # Play's lettering moved from its original row (y 103) to the first menu row (182), Exit's from 342 to 262.
        self.assertEqual(bmp_pixel(data, 302 + 120, 182 + 20), INK)
        self.assertEqual(bmp_pixel(data, 302 + 120, 262 + 20), INK)
        self.assertEqual(bmp_pixel(data, 302 + 120, 103 + 20), BACK)
        self.assertEqual(bmp_pixel(data, 302 + 120, 342 + 20), BACK)
        # Around the lettering only the background shows: the bitmaps' parchment is cut away.
        self.assertEqual(bmp_pixel(data, 302 + 30, 182 + 20), BACK)


class Package(unittest.TestCase):
    """package_release.py ships OblivionLauncher64 in the Linux archive, with the font's and stb's licences."""

    def test_linux_archive(self):
        tmp = tempfile.mkdtemp(prefix='launcher-pkg-')
        try:
            root = os.path.join(tmp, 'repo')
            for rel in ('toolchain/tools/package_release.py', 'src/ThirdParty/volk/volk.h',
                        'src/ThirdParty/vma/vk_mem_alloc.h', 'toolchain/deps/stb-9f755b6/LICENSE',
                        'toolchain/deps/uncialantiqua-e2eaacb/OFL.txt'):
                write(os.path.join(root, rel), read(os.path.join(ROOT, rel), 'rb'), 'wb')
            shutil.copytree(os.path.join(ROOT, 'toolchain', 'glyphs'), os.path.join(root, 'toolchain', 'glyphs'))
            for rel, data in (('build/linux/Oblivion', 'elf'), ('build/linux/OblivionLauncher64', 'launcher'),
                              ('build/linux-deps/licenses/SDL2-LICENSE.txt', 'l'),
                              ('toolchain/ffmpeg-linux-x86_64/LICENSE.txt', 'l'),
                              ('toolchain/ffmpeg-linux-x86_64/lib/libavcodec.so.61', 'so')):
                write(os.path.join(root, rel), data)
            os.chmod(os.path.join(root, 'build/linux/OblivionLauncher64'), 0o755)
            bindir = os.path.join(tmp, 'bin')   # strip would reject the stand-in binaries
            write(os.path.join(bindir, 'strip'), '#!/bin/sh\n')
            os.chmod(os.path.join(bindir, 'strip'), 0o755)
            env = dict(os.environ, PATH=bindir + os.pathsep + os.environ.get('PATH', ''))
            subprocess.run([sys.executable, '-I', os.path.join(root, 'toolchain', 'tools', 'package_release.py'),
                            'linux-x86_64', 'test', '--out', os.path.join(tmp, 'dist')],
                           check=True, env=env, stdout=subprocess.DEVNULL)
            with tarfile.open(os.path.join(tmp, 'dist', 'viblivion-test-linux-x86_64.tar.gz')) as t:
                info = t.getmember('OblivionLauncher64')
                self.assertTrue(info.mode & 0o111, oct(info.mode))
                names = t.getnames()
                self.assertIn('viblivion-licenses/UncialAntiqua-OFL.txt', names)
                self.assertIn('viblivion-licenses/stb-LICENSE.txt', names)
                self.assertNotIn('extract-gog.py', names)
                self.assertIn('OblivionLauncher64', t.extractfile('VIBLIVION-README.txt').read().decode())
        finally:
            shutil.rmtree(tmp, ignore_errors=True)


@unittest.skipUnless(os.environ.get('GOG_TEST_REAL_INNOEXTRACT'), 'set GOG_TEST_REAL_INNOEXTRACT=1')
class RealInnoextract(unittest.TestCase):
    def test_new_enough(self):
        out = subprocess.run(['innoextract', '--version'], capture_output=True, text=True).stdout
        m = re.search(r'innoextract (\d+)\.(\d+)', out)
        self.assertTrue(m, out)
        self.assertGreaterEqual((int(m.group(1)), int(m.group(2))), (1, 8))


if __name__ == '__main__':
    unittest.main()
