#!/usr/bin/env python3
"""The Android app's words (res/values*/strings.xml): every one in all five languages, with the same
places, and every message the Java code shows among them. Names what is missing."""
from pathlib import Path
import re
import sys
import xml.etree.ElementTree as ET

ROOT = Path(__file__).resolve().parents[2] / 'tools/player-kit/android/app/src/main'
PLACE = re.compile(r'%\d\$s')
problems = []


def words(folder):
    root = ET.parse(ROOT / 'res' / folder / 'strings.xml').getroot()
    for bare in root.iter('string'):
        if re.search(r"(?<!\\)['\"]", bare.text or ''):
            problems.append(f"{folder}: {bare.get('name')}: a quote without its backslash is lost")
    return ({s.get('name'): s.text or '' for s in root.iter('string')},
            [i.text.removeprefix('@string/') for a in root.iter('string-array') for i in a])


english, phrases = words('values')
for folder in ('values-de', 'values-fr', 'values-es', 'values-it'):
    other, _ = words(folder)
    for name, text in english.items():
        if not other.get(name):
            problems.append(f'{folder} has no {name}: {text}')
        elif sorted(PLACE.findall(other[name])) != sorted(PLACE.findall(text)):
            problems.append(f"{folder}: {name}: its places don't match: {other[name]}")
    problems += [f'{folder}: {name} is not in values' for name in other if name not in english]
problems += [f'values: phrases names {name}, which is not there' for name in phrases if name not in english]
problems += [f'values: {name} is missing from phrases' for name in english if name.startswith('p_') and name not in phrases]

# The launcher's texts are set when it is made: a new language has to make it again (what it is doing is the process's).
ANDROID = '{http://schemas.android.com/apk/res/android}'
for activity in ET.parse(ROOT / 'AndroidManifest.xml').getroot().iter('activity'):
    if activity.get(ANDROID + 'name', '').endswith('LauncherActivity') and 'locale' in activity.get(ANDROID + 'configChanges', '').split('|'):
        problems.append('AndroidManifest.xml: LauncherActivity takes locale itself, and its texts would stay in the old language')

known = [english[name].replace("\\'", "'").replace('\\"', '"') for name in phrases if name in english]
patterns = [re.compile('.+?'.join(map(re.escape, PLACE.split(text))) + '$', re.S) for text in known]


def covered(text):
    text = text.strip()
    if text in ('', '7') or any(p.match(text) for p in patterns):
        return True
    for end in re.finditer(r'\n|(?<=\.) ', text):
        if covered(text[:end.start()]) and covered(text[end.end():]):
            return True
    return False


# Java's texts: what is shown (progress, a dialog, an exception's message), its pieces put together with "7" between.
used = set()
SHOWN = re.compile(r'\b(?:progress|progress\.accept|start|finished|message|IOException|setText|setContentDescription|toolFailed)\s*\(|\breturn (?=[^;]*")')
LITERAL = r'"((?:[^"\\]|\\.)*)"'
# The self-test's lines, a stage's name in the log, what buildProblem says in other words, and a version (the same everywhere).
LOG_ONLY = ('SELFTEST', 'elf-test', 'Disc check: ', 'No space left', 'Vulkan 7.7')
shown = 0


def messages(code, shown_by):
    """The texts in the calls and statements `shown_by` finds, each with 7 where a value goes."""
    for call in shown_by.finditer(code):
        rest, depth, end, quoted = code[call.end():], 0, 0, False
        while end < len(rest):  # to the call's closing bracket, or the statement's end
            c = rest[end]
            if quoted:
                end += c == '\\'
                quoted = c != '"'
            elif c == '"':
                quoted = True
            elif c in '([{':
                depth += 1
            elif c in ')]}' or c == ';':
                if depth == 0 or c == ';':
                    break
                depth -= 1
            end += 1
        # Each argument and each branch of a choice by itself.
        text = re.sub(LITERAL, lambda m: '"' + m.group(1).replace('?', '\x01').replace(':', '\x02').replace(',', '\x03').replace('+', '\x04') + '"', rest[:end])
        text = re.sub(r'\bnew [\w.]+\(', '(', text)
        while (short := re.sub(r'[\w.]+\([^()"]*\)', 'x', text)) != text:  # a call without a text in it: a value
            text = short
        for part in re.split(r'[?:,]', text):
            pieces = re.split(r'\+', part)
            if not any('"' in p for p in pieces):
                continue
            whole = ''.join(m.group(1) if (m := re.fullmatch(r'[\s()]*' + LITERAL + r'[\s()]*', p)) else '7' for p in pieces)
            whole = whole.replace('\x01', '?').replace('\x02', ':').replace('\x03', ',').replace('\x04', '+').replace('\\n', '\n').replace('\\"', '"')
            whole = re.sub('7{2,}', '7', whole)
            yield whole


for path in sorted(ROOT.glob('java/io/github/qilin1066/avf/*.java')):
    code = re.sub(r'(?m)(^|\s)//.*$', '', path.read_text(encoding='utf-8'))
    used |= set(re.findall(r'(?<!android\.)\bR\.string\.(\w+)', code))
    if path.name in ('GameList.java', 'ObjectCache.java', 'Phrases.java', 'TouchLayout.java'):  # (no words of theirs are shown)
        continue
    for whole in messages(code, SHOWN):
        if ' ' not in whole.strip() and '…' not in whole or any(w in whole for w in LOG_ONLY):
            continue
        shown += 1
        if not covered(whole):
            problems.append(f'{path.name}: no string says: {whole!r}')
# The disc check's answers, which the app passes on: std::format's {} is a value too.
code = re.sub(r'(?m)(^|\s)//.*$', '', (ROOT.parents[5] / 'recomp/src/identify.cpp').read_text(encoding='utf-8'))
code = re.sub(r'"\s*\n\s*"', '', code[code.index('Identity identify('):])
code = re.sub(r'\+ reason\([^()]*(?:\(\)[^()]*)*\)', '+ v + "."', code)  # (the disc reader's reason, a full stop after it)
answers = 0
for whole in messages(re.sub(r'\{\}', '7', code.replace('std::format', '').replace('std::string(', '(')), re.compile(r'\banswer\(\d, |\bi\.message = |const std::string (?:for_text|choose|unfinished) = ')):
    whole = re.sub(r'(?<=\.)7$', '', whole.strip())  # (a sentence of its own after it)
    if whole.endswith(':'):  # (one of two beginnings of the same sentence)
        whole += ' 7.'
    if whole.count(' ') < 2 or 'knows no build' in whole or 'the right disc' in whole:
        continue
    answers += 1
    if not covered(whole):
        problems.append(f'identify.cpp: no string says: {whole!r}')
if answers < 20:
    problems.append(f'only {answers} answers found in identify.cpp: this test reads it wrongly')
problems += [f'R.string.{name} is not in values' for name in sorted(used) if name not in english and name not in ('app_name', 'qilin_game')]
problems += [f'values: {name} is not used' for name in english if not name.startswith('p_') and name not in used]
if shown < 40:
    problems.append(f'only {shown} messages found in the Java code: this test reads it wrongly')
for problem in problems:
    print('FAIL', problem)
print(f"The app's words: {len(english)} in five languages, {shown} messages in the code, {len(problems)} problems")
sys.exit(1 if problems else 0)
