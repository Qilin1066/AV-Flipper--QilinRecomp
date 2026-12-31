#!/usr/bin/env python3
"""Run the actual Android overlay's pointer model on a desktop JVM."""
import argparse
from pathlib import Path
import subprocess
import sys
import tempfile

p = argparse.ArgumentParser(description=__doc__)
p.add_argument('--javac', default='javac')
p.add_argument('--java', default='java')
a=p.parse_args()
root=Path(__file__).resolve().parents[2]
# Java 8's language and library whatever the compiler (CI's Windows runners have 8 itself, which knows no --release).
version=subprocess.run([a.javac,'-version'],capture_output=True,text=True)
release=[] if ' 1.8' in version.stdout+version.stderr else ['--release','8','-Xlint:-options']
with tempfile.TemporaryDirectory() as tmp:
    subprocess.run([a.javac,*release,'-encoding','UTF-8','-d',tmp,
                    str(root/'tools/player-kit/android/app/src/main/java/io/github/qilin1066/avf/TouchLayout.java'),
                    str(root/'tools/player-kit/android/app/src/main/java/io/github/qilin1066/avf/DiscCheck.java'),
                    str(root/'tools/player-kit/android/app/src/main/java/io/github/qilin1066/avf/PhoneRules.java'),
                    str(root/'tools/tests/android/PhoneRulesTest.java'),
                    str(root/'tools/player-kit/android/app/src/main/java/io/github/qilin1066/avf/GameList.java'),
                    str(root/'tools/player-kit/android/app/src/main/java/io/github/qilin1066/avf/ImportCopy.java'),
                    str(root/'tools/player-kit/android/app/src/main/java/io/github/qilin1066/avf/LostSource.java'),
                    str(root/'tools/player-kit/android/app/src/main/java/io/github/qilin1066/avf/BuildRoom.java'),
                    str(root/'tools/player-kit/android/app/src/main/java/io/github/qilin1066/avf/ObjectCache.java'),
                    str(root/'tools/player-kit/android/app/src/main/java/io/github/qilin1066/avf/Phrases.java'),
                    str(root/'tools/player-kit/android/app/src/main/java/io/github/qilin1066/avf/SaveArchive.java'),
                    str(root/'tools/player-kit/android/app/src/main/java/io/github/qilin1066/avf/WholeZip.java'),
                    str(root/'tools/player-kit/android/app/src/main/java/io/github/qilin1066/avf/VulkanSupport.java'),
                    str(root/'tools/tests/android/TouchLayoutTest.java'),
                    str(root/'tools/tests/android/GameListTest.java'),
                    str(root/'tools/tests/android/ImportCopyTest.java'),
                    str(root/'tools/tests/android/BuildRoomTest.java'),
                    str(root/'tools/tests/android/ObjectCacheTest.java'),
                    str(root/'tools/tests/android/PhrasesTest.java'),
                    str(root/'tools/tests/android/SaveArchiveTest.java'),
                    str(root/'tools/tests/android/VulkanSupportTest.java'),
                    str(root/'tools/tests/android/DiscCheckTest.java')],check=True)
    subprocess.run([a.java,'-cp',tmp,'io.github.qilin1066.avf.TouchLayoutTest'],check=True)
    subprocess.run([a.java,'-cp',tmp,'io.github.qilin1066.avf.PhoneRulesTest'],check=True)
    # (And the other launcher logic with no Android classes: the games' descriptions, the disc check's message.)
    subprocess.run([a.java,'-cp',tmp,'io.github.qilin1066.avf.GameListTest'],check=True)
    subprocess.run([a.java,'-cp',tmp,'io.github.qilin1066.avf.DiscCheckTest'],check=True)
    subprocess.run([a.java,'-cp',tmp,'io.github.qilin1066.avf.ImportCopyTest'],check=True)
    subprocess.run([a.java,'-cp',tmp,'io.github.qilin1066.avf.BuildRoomTest'],check=True)
    subprocess.run([a.java,'-cp',tmp,'io.github.qilin1066.avf.ObjectCacheTest'],check=True)
    subprocess.run([a.java,'-cp',tmp,'io.github.qilin1066.avf.PhrasesTest'],check=True)
    subprocess.run([a.java,'-cp',tmp,'io.github.qilin1066.avf.SaveArchiveTest'],check=True)
    subprocess.run([a.java,'-cp',tmp,'io.github.qilin1066.avf.VulkanSupportTest'],check=True)
    # The app's words in five languages: each there, its places the same.
    subprocess.run([sys.executable,str(root/'tools/tests/android_words_test.py')],check=True)
    # A card or drive taken out, told as that (LostSource).
    subprocess.run([a.javac,*release,'-encoding','UTF-8','-d',tmp,
                    str(root/'tools/player-kit/android/app/src/main/java/io/github/qilin1066/avf/LostSource.java'),
                    str(root/'tools/tests/android/LostSourceTest.java')],check=True)
    subprocess.run([a.java,'-cp',tmp,'io.github.qilin1066.avf.LostSourceTest'],check=True)
    # What a power cut or a program Android ends would spoil (Durable, WorkNote).
    subprocess.run([a.javac,*release,'-encoding','UTF-8','-d',tmp,
                    str(root/'tools/player-kit/android/app/src/main/java/io/github/qilin1066/avf/Durable.java'),
                    str(root/'tools/player-kit/android/app/src/main/java/io/github/qilin1066/avf/WorkNote.java'),
                    str(root/'tools/tests/android/DurableTest.java')],check=True)
    subprocess.run([a.java,'-Dqilin.pause=1','-cp',tmp,'io.github.qilin1066.avf.DurableTest'],check=True)
