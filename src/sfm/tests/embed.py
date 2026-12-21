# Turns script_api.py into script_api.inl. The compiler of Visual Studio only takes short string literals.
import os
here = os.path.dirname(os.path.abspath(__file__))
lines = open(os.path.join(here, '..', 'script_api.py'), encoding='ascii').read().split('\n')
out = ['// Made from script_api.py by tests/embed.py. Do not edit.', 'static const char *const s_ScriptApi[] =', '{']
part = []
for l in lines + [None]:
    if l is None or sum(len(i) + 1 for i in part) > 8000:
        out.append('R"SFMPY(' + '\n'.join(part) + '\n)SFMPY",')
        part = []
    if l is not None:
        part.append(l)
out += ['};', '']
open(os.path.join(here, '..', 'script_api.inl'), 'w', encoding='ascii', newline='\n').write('\n'.join(out))
