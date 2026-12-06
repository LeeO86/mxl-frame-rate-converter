<script setup>
import { computed, onMounted, onUnmounted, ref } from "vue";
import Pill from "./components/Pill.vue";
import StatusTab from "./components/StatusTab.vue";
import SettingsTab from "./components/SettingsTab.vue";
import NmosTab from "./components/NmosTab.vue";
import { INPUT_STATE } from "./api.js";
import { live, startLive, stopLive } from "./store.js";

const tabs = [
  { id: "status", label: "Status", component: StatusTab },
  { id: "settings", label: "Settings", component: SettingsTab },
  { id: "nmos", label: "NMOS", component: NmosTab },
];

const current = ref("status");
const tab = computed(() => tabs.find((t) => t.id === current.value));
function onHash() {
  const id = location.hash.slice(1);
  if (tabs.some((t) => t.id === id)) current.value = id;
}
function go(id) {
  current.value = id;
  location.hash = id;
}

const s = computed(() => live.status);
const input = computed(() => INPUT_STATE[s.value?.input?.state] || { text: s.value?.input?.state || "–", kind: "neutral" });
const registration = computed(() => {
  const n = s.value?.nmos;
  if (!n) return null;
  if (!n.enabled) return { text: "NMOS off", kind: "neutral" };
  if (!n.registry) return { text: "no registry", kind: "neutral" };
  return n.registered ? { text: "registered", kind: "ok" } : { text: "not registered", kind: "warn" };
});

onMounted(() => {
  onHash();
  window.addEventListener("hashchange", onHash);
  startLive();
});
onUnmounted(() => {
  window.removeEventListener("hashchange", onHash);
  stopLive();
});
</script>

<template>
  <header>
    <h1>mxl-frame-rate-converter</h1>
    <span v-if="s" class="node">{{ s.converter.conversion || "no input" }} · delay {{ s.converter.delay_ms }} ms</span>
    <span class="spacer"></span>
    <Pill v-if="s" :text="`input ${input.text}`" :kind="input.kind" :title="s.input.reason || 'input state'" />
    <Pill v-if="s" :text="s.converter.gpu || 'no GPU'" :kind="s.converter.gpu ? 'neutral' : 'warn'" :title="s.converter.gpu ? 'CUDA device' : 'blend on the CPU'" />
    <Pill v-if="s && s.converter.mode_effective !== s.converter.mode" :text="`${s.converter.mode_effective} (${s.converter.reason})`" kind="warn" title="the mode that runs" />
    <Pill v-if="registration" :text="registration.text" :kind="registration.kind" title="NMOS registration" />
    <Pill :text="live.connected ? 'live' : 'offline'" :kind="live.connected ? 'ok' : 'bad'" title="/api/v1/events" />
    <span v-if="live.info" class="muted small">v{{ live.info.version }} · MXL {{ live.info.mxl_revision.slice(0, 7) }}</span>
  </header>
  <div v-if="live.error" class="banner bad">{{ live.error }}</div>
  <div v-else-if="live.everConnected && !live.connected" class="banner warn">Live updates lost. Reconnecting; values refresh every 2 s meanwhile.</div>
  <div v-if="live.actionError" class="banner bad">
    {{ live.actionError }}
    <span class="spacer"></span>
    <button class="btn small secondary" @click="live.actionError = ''">Dismiss</button>
  </div>
  <div v-if="live.notice" class="banner info">
    {{ live.notice }}
    <span class="spacer"></span>
    <button class="btn small secondary" @click="live.notice = ''">Dismiss</button>
  </div>
  <nav>
    <button v-for="t in tabs" :key="t.id" :class="{ active: current === t.id }" :aria-current="current === t.id ? 'page' : undefined" @click="go(t.id)">
      {{ t.label }}
    </button>
  </nav>
  <main>
    <component :is="tab.component" />
  </main>
</template>
