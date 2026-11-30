// Mede o tempo de funções do renderizador por frame; reporta frames lentos (> SLOW_MS).
const SLOW_MS = 30;
const HOOKS = [
  ['gow2', 0x351e560, 'TextureCache::Lookup'],
  ['gow2', 0x3520220, 'TextureCache::Load'],
  ['gow2', 0x3526bb0, 'TextureCache::PagesChanged'],
  ['gow2', 0x351fe90, 'TextureCache::RunGpuJobs'],
  ['gow2', 0x35278f0, 'TextureCache::EndFrame'],
  ['gow2', 0x3518030, 'GuestWatch::Watch'],
  ['gow2', 0x3424020, ''],
  ['gow2', 0x3426480, ''],
  ['gow2', 0x33f0950, ''],
  ['gow2', 0x34ecb10, 'VulkanBackend::Submit'],
  ['gow2', 0x34e81e0, 'VulkanBackend::UploadTexture'],
  ['gow2', 0x34e60e0, 'VulkanBackend::UploadGuestMemory'],
  ['librexruntime.so', 0x6a87a0, 'PhysicalHeap::EnableAccessCallbacks'],
  ['librexruntime.so', 0x6a7930, 'PhysicalHeap::TriggerCallbacks']
];
const N = HOOKS.length;
const acc = Memory.alloc(8 * 64), cnt = Memory.alloc(8 * 64), mx = Memory.alloc(8 * 64);
const ra_addr = Memory.alloc(8 * 32), ra_cnt = Memory.alloc(8 * 32), ra_us = Memory.alloc(8 * 32), pc_true = Memory.alloc(8);
const cm = new CModule(`
#include <gum/guminterceptor.h>
#include <glib.h>
extern gint64 acc[64]; extern gint64 cnt[64]; extern gint64 mx[64];
extern guint64 ra_addr[32]; extern gint64 ra_cnt[32]; extern gint64 ra_us[32]; extern gint64 pc_true;
static void ra_add (guint64 a, gint64 d) {
  for (int i = 0; i < 32; i++) {
    if (ra_addr[i] == a) { ra_cnt[i]++; ra_us[i] += d; return; }
    if (ra_addr[i] == 0) { ra_addr[i] = a; ra_cnt[i] = 1; ra_us[i] = d; return; }
  }
}
typedef struct { gint64 t; guint64 ra; } State;
void onEnter (GumInvocationContext * ic) {
  State * s = GUM_IC_GET_INVOCATION_DATA (ic, State);
  s->t = g_get_monotonic_time ();
  s->ra = GPOINTER_TO_SIZE (gum_invocation_context_get_return_address (ic));
}
void onLeave (GumInvocationContext * ic) {
  State * s = GUM_IC_GET_INVOCATION_DATA (ic, State);
  int id = GPOINTER_TO_INT (gum_invocation_context_get_listener_function_data (ic));
  gint64 d = g_get_monotonic_time () - s->t;
  acc[id] += d; cnt[id] += 1; if (d > mx[id]) mx[id] = d;
  if (id == 1) ra_add (s->ra, d);
  if (id == 2 && GPOINTER_TO_INT (gum_invocation_context_get_return_value (ic)) & 0xff) pc_true++;
}
gint64 now_us (void) { return g_get_monotonic_time (); }
`, { acc, cnt, mx, ra_addr, ra_cnt, ra_us, pc_true });
const nowUs = new NativeFunction(cm.now_us, 'int64', []);
const base = {};
for (const [m] of HOOKS) if (!base[m]) base[m] = Process.getModuleByName(m).base;
HOOKS.forEach(([m, off], i) => Interceptor.attach(base[m].add(off), cm, ptr(i)));
const sumAcc = new Array(N).fill(0), sumCnt = new Array(N).fill(0);
let last = null, frame = 0, slow = 0, sent = 0;
function read(i, p) { return Number(p.add(8 * i).readS64()); }
function zero() { for (let i = 0; i < N; i++) { acc.add(8*i).writeS64(0); cnt.add(8*i).writeS64(0); mx.add(8*i).writeS64(0); } }
Interceptor.attach(base['gow2'].add(0x367e430), { onEnter() {
  const t = Number(nowUs());
  frame++;
  if (last !== null) {
    const dt = (t - last) / 1000;
    const parts = [];
    for (let i = 0; i < N; i++) {
      const a = read(i, acc), c = read(i, cnt), x = read(i, mx);
      sumAcc[i] += a; sumCnt[i] += c;
      if (dt > SLOW_MS && a > 1000) parts.push(`${HOOKS[i][2]} ${(a/1000).toFixed(1)}ms/${c}x max ${(x/1000).toFixed(1)}`);
    }
    if (dt > SLOW_MS && dt < 1000 && sent < 3000) {
      const ras = [];
      for (let k = 0; k < 32; k++) {
        const a = ra_addr.add(8*k).readU64(); if (a.equals(0)) break;
        ras.push(`+0x${ptr(a.toString()).sub(base["gow2"]).toString(16)} ${ra_cnt.add(8*k).readS64()}x ${(Number(ra_us.add(8*k).readS64())/1000).toFixed(1)}ms`);
      }
      slow++; sent++; send({ t: Date.now(), frame, dt: dt.toFixed(1), parts, load_callers: ras, pages_changed_true: Number(pc_true.readS64()) });
    }
    if (frame % 1800 === 0) {
      const avg = [];
      for (let i = 0; i < N; i++) if (sumAcc[i] > 0) avg.push(`${HOOKS[i][2]} ${(sumAcc[i]/1800/1000).toFixed(2)}ms ${(sumCnt[i]/1800).toFixed(0)}x`);
      send({ baseline: frame, slow, avg }); sumAcc.fill(0); sumCnt.fill(0); slow = 0;
    }
  }
  last = t; zero();
  for (let k = 0; k < 32; k++) { ra_addr.add(8*k).writeU64(0); ra_cnt.add(8*k).writeS64(0); ra_us.add(8*k).writeS64(0); }
  pc_true.writeS64(0);
}});
send({ ready: N + ' hooks' });
