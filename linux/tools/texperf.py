#!/usr/bin/env python3
# Amostras do perf (CLOCK_REALTIME, -g) da thread de render dentro dos frames com rajada de textura
# (linhas "gow2_textures: frame N: ..." do gow2.log, com --gow2_texture_phase_log_ms). Mostra o que roda abaixo de
# TextureCache::Load (filhos diretos e caminhos de 2 níveis) e o total por função "folha".
import re, subprocess, sys, collections, datetime
log, perf = sys.argv[1], sys.argv[2]
wins = []
for l in open(log, errors='ignore'):
    m = re.match(r'\[(\d{4}-\d\d-\d\d \d\d:\d\d:\d\d\.\d+)\].*gow2_textures: frame (\d+): (\d+) loads ([\d.]+) ms', l)
    if m:
        t = datetime.datetime.strptime(m.group(1), '%Y-%m-%d %H:%M:%S.%f').timestamp()
        wins.append((t - 0.080, t + 0.002, int(m.group(3)), float(m.group(4))))
out = subprocess.run(['perf', 'script', '-i', perf, '-F', 'time,ip,sym', '--ns'], capture_output=True, text=True).stdout
samples = []  # (time, [frames leaf->root])
cur_t, stack = None, []
for line in out.splitlines():
    m = re.match(r'^\s*(\d+\.\d+):\s*$', line)
    if m:
        if cur_t is not None: samples.append((cur_t, stack))
        cur_t, stack = float(m.group(1)), []
        continue
    m = re.match(r'^\s+[0-9a-f]+\s+(.*)$', line)
    if m and cur_t is not None:
        sym = re.sub(r'\(.*', '', m.group(1).replace('(anonymous namespace)::', '')).strip()
        stack.append(sym[:70])
if cur_t is not None: samples.append((cur_t, stack))
if not samples: print('sem amostras'); sys.exit()
t0, t1 = samples[0][0], samples[-1][0]
wins = [w for w in wins if w[1] >= t0 and w[0] <= t1]
print(f'perf {t1-t0:.0f} s, {len(samples)} amostras; {len(wins)} rajadas de textura na janela '
      f'({sum(w[2] for w in wins)} cargas, {sum(w[3] for w in wins):.0f} ms de Load pelo log)')
inwin = [s for s in samples if any(a <= s[0] <= b for a, b, _, _ in wins)]
LOAD = 'xenos::renderer::TextureCache::Load'
under = [st for _, st in inwin if any(f.startswith(LOAD) for f in st)]
print(f'{len(inwin)} amostras dentro das rajadas, {len(under)} dentro de TextureCache::Load')
child1, child2, leaf = collections.Counter(), collections.Counter(), collections.Counter()
for st in under:
    i = max(k for k, f in enumerate(st) if f.startswith(LOAD))   # o Load mais externo
    path = st[:i][::-1]   # da chamada logo abaixo do Load até a folha
    leaf[st[0]] += 1
    if path:
        child1[path[0]] += 1
        child2[' > '.join(path[:4])] += 1
    else:
        child1['(no próprio Load)'] += 1
n = max(len(under), 1)
print('--- filhos diretos de Load'); [print(f'{100*c/n:5.1f}%  {k}') for k, c in child1.most_common(12)]
print('--- caminhos de 2 níveis'); [print(f'{100*c/n:5.1f}%  {k}') for k, c in child2.most_common(15)]
print('--- folhas (onde a CPU estava)'); [print(f'{100*c/n:5.1f}%  {k}') for k, c in leaf.most_common(15)]
