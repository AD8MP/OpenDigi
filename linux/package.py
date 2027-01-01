# Makes OpenRTTY-Linux.tar.gz in the folder above from the openrtty.exe built before it, on Windows or Linux:
#   python linux/package.py [libsqlite3-0.dll]
# Wine has no SQLite of its own, so libsqlite3-0.dll goes along: the one named, or the one MinGW-w64 has beside g++.
import io, os, re, shutil, sys, tarfile, time
R = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
def rd(p):
    with open(os.path.join(R, p), 'rb') as f: return f.read()
def text(p): return rd(p).replace(b'\r\n', b'\n').replace(b'@VERSION@', ver.encode())
ver = re.search(r'#define APP_VERSION "([^"]+)"', rd('src/store.h').decode()).group(1)
exe = rd('openrtty.exe')
if ver.encode('utf-16-le') not in exe: raise SystemExit('openrtty.exe is not version ' + ver)
near = os.path.dirname(shutil.which('g++') or '')
dll = sys.argv[1] if len(sys.argv) > 1 else os.path.join(near, 'libsqlite3-0.dll')
if not os.path.exists(dll): raise SystemExit('libsqlite3-0.dll not found: name it, or put MinGW-w64 in the PATH')
with tarfile.open(os.path.join(R, 'OpenRTTY-Linux.tar.gz'), 'w:gz') as t:
    for name, data in [('openrtty.exe', exe), ('libsqlite3-0.dll', rd(os.path.abspath(dll))), ('openrtty.sh', text('linux/openrtty.sh')), ('openrtty.png', rd('linux/openrtty.png')), ('README.txt', text('linux/README.txt')),
                       ('LICENSE.txt', text('LICENSE')), ('THIRD-PARTY-NOTICES.txt', text('THIRD-PARTY-NOTICES.txt'))]:
        i = tarfile.TarInfo('OpenRTTY/' + name)
        i.size, i.mtime, i.mode = len(data), int(time.time()), 0o755 if name.endswith('.sh') else 0o644
        t.addfile(i, io.BytesIO(data))
print('Built OpenRTTY-Linux.tar.gz, version ' + ver)
