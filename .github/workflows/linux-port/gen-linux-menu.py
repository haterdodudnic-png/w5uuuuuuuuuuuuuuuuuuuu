#!/usr/bin/env python3
"""Gera o menu do painel: menu base do Homura + submenu "Apps do Linux" (lido dos .desktop do sistema)."""
import glob, re, sys
base = open(sys.argv[1], encoding='utf-8').read().rstrip('\n').split('\n')
out = []
for l in base:
    out.append(l)
    if l.startswith('&settings,'):
        out.append('&linux,folder,Apps do Linux')
apps = {}
for f in sorted(glob.glob('/usr/share/applications/*.desktop')):
    sec = None; d = {}
    for l in open(f, encoding='utf-8', errors='ignore'):
        l = l.strip()
        if l.startswith('['): sec = l; continue
        if sec == '[Desktop Entry]' and '=' in l:
            k, v = l.split('=', 1)
            d.setdefault(k, v)
    if d.get('NoDisplay') == 'true' or d.get('Hidden') == 'true' or d.get('Type') != 'Application' or 'Exec' not in d: continue
    name = d.get('Name[pt_BR]') or d.get('Name') or f
    ex = re.sub(r'\s%[a-zA-Z]', '', d['Exec']).replace('%%', '%').strip()
    if ',' in ex or ',' in name: continue
    if d.get('Terminal') == 'true': ex = 'xterm -e ' + ex
    apps[name] = ex
out.append(':linux')
pref = [('Firefox', 'zaphoxbrowser')]
done = set()
for n, icon in pref:
    for name, ex in apps.items():
        if name.lower().startswith(n.lower()) and name not in done:
            out.append(f'exec xbridge -W 1000 -H 600 -t {name.split()[0]} -- {ex},{icon},{name}'); done.add(name)
for name, ex in sorted(apps.items(), key=lambda x: x[0].lower()):
    if name in done: continue
    out.append(f'exec xbridge -W 1000 -H 600 -t {name.split()[0]} -- {ex},folder,{name}')
print('\n'.join(out))
