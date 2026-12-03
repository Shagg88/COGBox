// Mede o tempo de funções do renderizador por frame; reporta frames lentos (> SLOW_MS).
const SLOW_MS = 30;
const HOOKS = [
  ['gow2', 0x351e240, 'TextureCache::Lookup'],
  ['gow2', 0x351fda0, 'TextureCache::Load'],
  ['gow2', 0x3526730, 'TextureCache::PagesChanged'],
  ['gow2', 0x351fa10, 'TextureCache::RunGpuJobs'],
  ['gow2', 0x3527470, 'TextureCache::EndFrame'],
  ['gow2', 0x3517d20, 'GuestWatch::Watch'],
  ['gow2', 0x3423d10, ''],
  ['gow2', 0x3426170, ''],
  ['gow2', 0x33f0640, ''],
  ['gow2', 0x34ec800, 'VulkanBackend::Submit'],
  ['gow2', 0x34e7ed0, 'VulkanBackend::UploadTexture'],
  ['gow2', 0x34e5dd0, 'VulkanBackend::UploadGuestMemory'],
  ['librexruntime.so', 0x6a87a0, 'PhysicalHeap::EnableAccessCallbacks'],
  ['librexruntime.so', 0x6a7930, 'PhysicalHeap::TriggerCallbacks']
];
const N = HOOKS.length;
const acc = Memory.alloc(8 * 64), cnt = Memory.alloc(8 * 64), mx = Memory.alloc(8 * 64);
const cm = new CModule(`
#include <gum/guminterceptor.h>
#include <glib.h>
extern gint64 acc[64]; extern gint64 cnt[64]; extern gint64 mx[64];
typedef struct { gint64 t; } State;
void onEnter (GumInvocationContext * ic) {
  State * s = GUM_IC_GET_INVOCATION_DATA (ic, State);
  s->t = g_get_monotonic_time ();
}
void onLeave (GumInvocationContext * ic) {
  State * s = GUM_IC_GET_INVOCATION_DATA (ic, State);
  int id = GPOINTER_TO_INT (gum_invocation_context_get_listener_function_data (ic));
  gint64 d = g_get_monotonic_time () - s->t;
  acc[id] += d; cnt[id] += 1; if (d > mx[id]) mx[id] = d;
}
gint64 now_us (void) { return g_get_monotonic_time (); }
`, { acc, cnt, mx });
const nowUs = new NativeFunction(cm.now_us, 'int64', []);
const base = {};
for (const [m] of HOOKS) if (!base[m]) base[m] = Process.getModuleByName(m).base;
HOOKS.forEach(([m, off], i) => Interceptor.attach(base[m].add(off), cm, ptr(i)));
const sumAcc = new Array(N).fill(0), sumCnt = new Array(N).fill(0);
let last = null, frame = 0, slow = 0, sent = 0;
function read(i, p) { return Number(p.add(8 * i).readS64()); }
function zero() { for (let i = 0; i < N; i++) { acc.add(8*i).writeS64(0); cnt.add(8*i).writeS64(0); mx.add(8*i).writeS64(0); } }
Interceptor.attach(base['gow2'].add(0x367dc60), { onEnter() {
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
    if (dt > SLOW_MS && dt < 1000 && sent < 3000) { slow++; sent++; send({ t: Date.now(), frame, dt: dt.toFixed(1), parts }); }
    if (frame % 1800 === 0) {
      const avg = [];
      for (let i = 0; i < N; i++) if (sumAcc[i] > 0) avg.push(`${HOOKS[i][2]} ${(sumAcc[i]/1800/1000).toFixed(2)}ms ${(sumCnt[i]/1800).toFixed(0)}x`);
      send({ baseline: frame, slow, avg }); sumAcc.fill(0); sumCnt.fill(0); slow = 0;
    }
  }
  last = t; zero();
}});
send({ ready: N + ' hooks' });
