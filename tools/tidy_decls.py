#!/usr/bin/env python3
"""Tidy a spliced C file: include the project headers it needs, drop
declarations those headers already provide, drop declarations nothing uses,
and order types before other declarations.

    python tools/tidy_decls.py src/main/foo.c [...]
"""
import sys, re
sys.path.insert(0, 'tools'); import splice
HEADERS = ['psyq.h', 'main/memory.h', 'main/filesystem.h', 'main/task.h', 'main/game_state.h', 'main/menu.h', 'main/battle.h', 'main/sprite.h']
provided = {}
for h in HEADERS:
    for it in splice.top_level_items(open('include/' + h).read()):
        n = splice.declared_name(it)
        if n and not it.startswith('#'):
            provided[n] = h

def declared_names(item):
    """Find one name per top-level declarator, keeping None for unknown names."""
    code = splice.strip_comments(item).strip()
    if code.startswith('#') or not code.endswith(';') or ',' not in code:
        return [splice.declared_name(item)]

    names = []
    start = depth = 0
    # Ignore punctuation in literals and commas inside parameters, bounds and types.
    for m in re.finditer(r"""'(?:\\.|[^'\\])*'|"(?:\\.|[^"\\])*"|[][(){},]""", code, re.S):
        token = m[0]
        if token in '([{':
            depth += 1
        elif token in ')]}':
            depth -= 1
        elif token == ',' and depth == 0:
            names.append(splice.declared_name(code[start:m.start()] + ';'))
            start = m.end()
    names.append(splice.declared_name(code[start:]))
    return names

def tidy(path):
    text = open(path).read()
    items = splice.top_level_items(text)
    # Functions, INCLUDE_* lines and initialized data definitions keep their
    # place: their order sets the order of .text/.rodata/.data/.sdata.
    def initialized(it):
        code = splice.strip_comments(it).strip()
        return '=' in code.split('{')[0] and not code.startswith(('typedef', 'extern', '#'))
    body, decls = [], []
    conditional_depth = 0
    for it in items:
        code = splice.strip_comments(it).strip()
        directive = re.match(r'#\s*(if|ifdef|ifndef|elif|else|endif)\b', code)
        if directive:
            body.append(it)
            if directive[1] in ('if', 'ifdef', 'ifndef'):
                conditional_depth += 1
            elif directive[1] == 'endif':
                conditional_depth -= 1
        elif code.startswith('#include'):
            continue
        elif (conditional_depth > 0 or splice.function_name(it) or initialized(it)
              or code.startswith(('INCLUDE_ASM', 'INCLUDE_RODATA'))):
            body.append(it)
        else:
            decls.append(it)
    m = re.match(r'\s*(/\*.*?\*/)', text, re.S)
    header_comment = m.group(1) if m else ''
    used_text = '\n'.join(body)
    need = set()
    # Keep the whole statement if any name is used by functions or kept decls.
    names = {d: declared_names(d) for d in decls}
    keep = [d for d in decls if not all(n in provided for n in names[d])]
    changed = True
    while changed:
        changed = False
        ref = used_text + '\n'.join(keep)
        for d in list(keep):
            others = ref.replace(d, '')
            if all(n and not re.search(rf'\b{re.escape(n)}\b', others) for n in names[d]):
                keep.remove(d); changed = True
    ref = used_text + '\n'.join(keep)
    incs = ['common.h'] + [h for h in HEADERS if any(re.search(rf'\b{re.escape(n)}\b', ref) for n, hh in provided.items() if hh == h)]
    # Keep includes this script doesn't manage (e.g. gte.h, whose macros
    # would otherwise compile as implicit function calls).
    existing = re.findall(r'^#include "([^"]+)"', text, re.M)
    incs += [h for h in existing if h not in incs and h not in HEADERS]
    if 'gte.h' not in incs and re.search(r'\bgte_\w+\(', used_text):
        incs.append('gte.h')
    if 'stack.h' not in incs and re.search(r'\b(STACK_SWITCH|STACK_RESTORE|GET_RA)\(', used_text):
        incs.append('stack.h')
    # header files include their own deps; keep includes deterministic
    out = header_comment + '\n' + ''.join(f'#include "{h}"\n' for h in incs) + '\n'
    macros = [d for d in keep if splice.strip_comments(d).strip().startswith('#')]
    types = [d for d in keep if d not in macros and 'typedef' in splice.strip_comments(d)]
    others = [d for d in keep if d not in types and d not in macros]
    if macros: out += '\n'.join(macros) + '\n\n'
    if types: out += '\n\n'.join(types) + '\n\n'
    if others: out += '\n'.join(others) + '\n\n'
    out += '\n\n'.join(body) + '\n'
    open(path, 'w').write(out)
    print(f'{path}: kept {len(keep)} of {len(decls)} declarations; includes {incs}')
for p in sys.argv[1:]:
    tidy(p)
