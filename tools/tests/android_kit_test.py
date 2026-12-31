#!/usr/bin/env python3
"""Audit the downloadable kit and each game's cross-linked Android library."""
import argparse
from pathlib import Path, PurePosixPath
import re
import subprocess
import xml.etree.ElementTree as ET
import zipfile

p = argparse.ArgumentParser(description=__doc__)
p.add_argument('kit', type=Path)
p.add_argument('--libraries', type=Path, required=True, help='the build folder: lib<game>_android_link_check.so')
p.add_argument('--readelf', type=Path, required=True)
a = p.parse_args()
GAMES = {'supermonkeyball': 'GMBE8P', 'supermonkeyball2': 'GM2E8P', 'fzerogx': 'GFZE01', 'fzeroax': 'GFZJ8P'}
with zipfile.ZipFile(a.kit) as z:
    names = z.namelist()
    tops = {PurePosixPath(n).parts[0] for n in names}
    assert len(tops) == 1, tops
    top = tops.pop() + '/'
    required = ['lib/libavf_android_kit.a', 'include/qilin/rt/system.hpp', 'include/dsp_core.hpp',
                'app/src/main/java/org/libsdl/app/SDLActivity.java', 'app/src/main/java/io/github/qilin1066/avf/GameActivity.java',
                'gradlew', 'gradlew.bat', 'gradle/wrapper/gradle-wrapper.jar', 'build-apk.py', 'game.txt', 'VERSION',
                'README.txt', 'android_setup.py', 'dependencies.json', 'LICENSE.txt', 'LICENSES/Gradle-LICENSE.txt']
    for game, disc in GAMES.items():
        required += [f'lib/lib{game}.a', f'games/{game}.txt', f'plans/{disc}/plan.tsv']
    for n in required:
        assert len(z.read(top + n)) > 0, n
    for n in names:
        path = PurePosixPath(n)
        assert '..' not in path.parts and not path.is_absolute(), n
        # (Every disc image type the builders take: a compressed image is game data as much as an ISO.)
        assert path.suffix.lower() not in ('.dol', '.iso', '.gcm', '.ciso', '.gcz', '.rvz', '.wia', '.rel', '.apk'), n
        assert 'generated' not in path.parts and not path.name.startswith('lifted_'), n
    ns = '{http://schemas.android.com/apk/res/android}'
    manifest = ET.fromstring(z.read(top + 'app/src/main/AndroidManifest.xml'))
    vulkan = next(x for x in manifest.findall('uses-feature') if x.get(ns+'name') == 'android.hardware.vulkan.version')
    assert int(vulkan.get(ns+'version'), 0) == (1 << 22) | (3 << 12)
    assert vulkan.get(ns+'required') == 'true'
    asked = [x.get(ns+'name') for x in manifest.iter() if x.tag.startswith('uses-permission') or x.tag == 'permission']
    assert sorted(asked) == ['android.permission.' + x for x in ('FOREGROUND_SERVICE', 'FOREGROUND_SERVICE_DATA_SYNC',
                                                                 'POST_NOTIFICATIONS', 'VIBRATE', 'WAKE_LOCK')], asked
    gradle = z.read(top + 'app/build.gradle').decode()
    assert "getOrElse('arm64-v8a')" in gradle and 'minSdk 33' in gradle
for game in GAMES:
    library = a.libraries / f'lib{game}_android_link_check.so'
    symbols = subprocess.check_output([a.readelf, '--dyn-syms', '--wide', library], text=True)
    for name in ('JNI_OnLoad', 'SDL_main', 'Java_io_github_qilin1066_avf_GameActivity_nativeTouch',
                 'Java_io_github_qilin1066_avf_GameActivity_nativeConfigure', 'Java_io_github_qilin1066_avf_GameActivity_nativeResumed',
                 'Java_io_github_qilin1066_avf_GameActivity_nativeUiState', 'Java_io_github_qilin1066_avf_GameActivity_nativeSettings',
                 'Java_io_github_qilin1066_avf_GameActivity_nativeSurface'):
        assert re.search(r'\bGLOBAL\s+DEFAULT\s+(?!UND)\S+\s+' + name + r'\b', symbols), name
    headers = subprocess.check_output([a.readelf, '--program-headers', '--wide', library], text=True)
    for line in headers.splitlines():
        if line.lstrip().startswith('LOAD '):
            assert int(line.split()[-1], 16) >= 16384, line
print('Android kit: manifest, ARM64/API floor, JNI exports, 16 KB ELF alignment and no game payload: passed')
