"""Lists every Spanish text the interface translates: literals inside T(...) / Lazy(...) calls
(and the Good/Pattern/RegistryFix results of FixesEngine),
plus the static tables read through T() at draw time (Cleaner ops, Repair steps, BusyText).
Usage: python tools/lang_keys.py [--missing]  (--missing: keys absent from LangTable.inc)"""
import re, sys, pathlib
root = pathlib.Path(__file__).resolve().parent.parent / 'src'
lit = re.compile(r'L"((?:[^"\\]|\\.)*)"')

def calls(src):
    for m in re.finditer(r'\b(?:T|Lazy|Good|Pattern|RegistryFix|say|note|Pat|legend|key)\(', src):
        i, depth = m.end(), 1
        while i < len(src) and depth:
            c = src[i]
            if c == '"':
                i += 1
                while src[i] != '"': i += 2 if src[i] == '\\' else 1
            elif c == '(': depth += 1
            elif c == ')': depth -= 1
            i += 1
        yield src[m.end():i - 1]

keys = []
for f in sorted(root.rglob('*.cpp')) + sorted(root.rglob('*.h')):
    s = f.read_text(encoding='utf-8-sig')
    spans = list(calls(s))
    # Static tables translated at draw: Cleaner ops, Repair step definitions, BusyText.
    spans += re.findall(r'ops_\[\d\] = \{([^;]*)', s)
    spans += re.findall(r'BusyText\(\) const override \{([^}]*)\}', s)
    spans += re.findall(r'const (?:SeasonInfo|ModeInfo) k\w+\[\] = \{(.*?)\};', s, re.S)
    spans += re.findall(r'kLangEs\[\] = \{([^}]*)\}', s)
    spans += re.findall(r'(\{ L"Limpieza", Glyph.*?\};)', s, re.S)
    # Unidades: texts handed to VolText()/bad()/watch() and tables marked // i18n-table ... // end-table.
    spans += re.findall(r'VolText\(((?:days[^?]*\? )?L".*?), (?:v|it\.v)\.letter', s, re.S)
    spans += re.findall(r'\b(?:bad|watch)\((L"[^"]*")\)', s)
    spans += re.findall(r'// i18n-table(.*?)// end-table', s, re.S)
    for st in re.findall(r'steps_\[\d\] = \{([^;]*)', s):   # title, desc and phase; not the commands
        f6 = lit.findall(st); spans.append(' '.join('L"%s"' % f6[j] for j in (0, 1, 5)))
    for sp in spans:
        for k in lit.findall(sp):
            if k and not k.startswith(('del ', 'rd ', 'PowerShell', '\\x', 'DISM ')) and re.search(r'[A-Za-zÁÉÍÓÚáéíóúñ]', k) and k not in keys:
                keys.append(k)

if '--missing' in sys.argv:
    table = (root / 'core' / 'LangTable.inc').read_text(encoding='utf-8-sig')
    have = set(m.group(1) for m in re.finditer(r'^\s*\{ L"((?:[^"\\]|\\.)*)"', table, re.M))
    keys = [k for k in keys if k not in have]
for k in keys: print(k)
