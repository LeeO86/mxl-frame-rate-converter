<script setup>
// Input, conversion, output and health at a glance, with the counters of /metrics.
import { computed } from "vue";
import Pill from "./Pill.vue";
import IdCode from "./IdCode.vue";
import { INPUT_STATE, num } from "../api.js";
import { live } from "../store.js";

const s = computed(() => live.status);
const i = computed(() => s.value?.input || {});
const c = computed(() => s.value?.converter || {});
const o = computed(() => s.value?.output || {});
const inPill = computed(() => INPUT_STATE[i.value.state] || { text: i.value.state || "–", kind: "neutral" });
const yes = (v) => ({ text: v ? "yes" : "no", kind: v ? "ok" : "warn" });
const share = (part, all) => (all > 0 ? `${((100 * part) / all).toFixed(1)} %` : "–");
</script>

<template>
  <div v-if="!s" class="panel empty">The converter does not answer yet.</div>
  <template v-else>
    <div class="grid quad">
      <div class="panel">
        <h3>Input <span class="spacer"></span><Pill v-bind="inPill" /></h3>
        <dl class="kv">
          <dt>Format</dt>
          <dd>{{ i.format || "–" }}</dd>
          <dt>Label</dt>
          <dd>{{ i.label || "–" }}</dd>
          <dt>Why</dt>
          <dd>{{ i.reason || "–" }}</dd>
          <dt>Grains</dt>
          <dd>{{ num(i.grains) }} <span class="muted small">(fields for interlaced input; resyncs {{ num(i.resyncs) }})</span></dd>
          <dt>Age of the newest</dt>
          <dd>{{ num(i.latency_ms, 1) }} ms</dd>
          <dt>Flow</dt>
          <dd><IdCode :id="i.route?.enable ? i.route.flow_id : null" /> <span v-if="!i.route?.enable" class="muted small">not routed</span></dd>
        </dl>
      </div>
      <div class="panel">
        <h3>Conversion</h3>
        <dl class="kv">
          <dt>What runs</dt>
          <dd>{{ c.conversion || "–" }}</dd>
          <dt>Mode</dt>
          <dd>
            {{ c.mode_effective }}
            <span v-if="c.mode_effective !== c.mode" class="muted">(set: {{ c.mode }}, {{ c.reason }})</span>
          </dd>
          <dt>Deinterlacer</dt>
          <dd>{{ c.deinterlace ? c.deinterlace.replace("_", " ") : "– (progressive input)" }}</dd>
          <dt>Delay</dt>
          <dd>{{ c.delay_ms }} ms <span class="muted small">(video only: delay the audio by the same)</span></dd>
          <dt>GPU</dt>
          <dd>{{ c.gpu || "none: blend and line average on the CPU" }}</dd>
          <dt>Time per picture</dt>
          <dd>last {{ num(c.ms_last, 1) }} · average {{ num(c.ms_avg, 1) }} · max {{ num(c.ms_max, 1) }} ms</dd>
        </dl>
      </div>
      <div class="panel">
        <h3>Output <span class="spacer"></span><Pill :text="o.writing ? 'writing' : o.enabled === false ? 'off by NMOS' : 'not writing'" :kind="o.writing ? 'ok' : o.enabled === false ? 'warn' : 'bad'" /></h3>
        <dl class="kv">
          <dt>Format</dt>
          <dd>{{ o.format }} v210</dd>
          <dt>Pictures</dt>
          <dd>{{ num(o.frames) }}</dd>
          <dt>Late</dt>
          <dd>{{ num(o.late) }}</dd>
          <dt>Repeated</dt>
          <dd>{{ num(o.repeated) }} <span class="muted small">(the converted picture was not ready)</span></dd>
          <dt>Domain</dt>
          <dd><IdCode :id="o.domain_id" /></dd>
          <dt>Flow</dt>
          <dd><IdCode :id="o.flow_id" /></dd>
        </dl>
      </div>
      <div class="panel">
        <h3>Health <span class="spacer"></span><Pill :text="live.ready?.status === 200 ? 'ready' : 'not ready'" :kind="live.ready?.status === 200 ? 'ok' : 'warn'" title="/readyz" /></h3>
        <dl class="kv">
          <dt>Converter and writer run</dt>
          <dd><Pill v-bind="yes(s.live)" /></dd>
          <dt>Ready</dt>
          <dd><Pill v-bind="yes(s.ready)" /></dd>
          <dt>Live updates</dt>
          <dd><Pill :text="live.connected ? 'connected' : 'reconnecting'" :kind="live.connected ? 'ok' : 'warn'" /></dd>
          <dt>Version</dt>
          <dd>{{ live.info?.version || "–" }}</dd>
          <dt>CUDA</dt>
          <dd>{{ live.info?.cuda || "–" }}</dd>
          <dt>MXL</dt>
          <dd><IdCode :id="live.info?.mxl_revision || null" /></dd>
        </dl>
      </div>
    </div>
    <div class="panel">
      <h3>Counters</h3>
      <table>
        <thead>
          <tr><th>Counter</th><th class="num">Value</th><th class="num">Share of output</th><th>Meaning</th></tr>
        </thead>
        <tbody>
          <tr><td>Interpolated</td><td class="num">{{ num(c.interpolated) }}</td><td class="num">{{ share(c.interpolated, o.frames) }}</td><td class="muted">built from two input pictures</td></tr>
          <tr><td>Copied</td><td class="num">{{ num(c.copied) }}</td><td class="num">{{ share(c.copied, o.frames) }}</td><td class="muted">fell on an input picture</td></tr>
          <tr><td>Fields deinterlaced</td><td class="num">{{ num(c.deinterlaced) }}</td><td class="num">–</td><td class="muted">fields made into full pictures</td></tr>
          <tr :class="{ dim: !c.fallback_late }"><td>Late → blend</td><td class="num">{{ num(c.fallback_late) }}</td><td class="num">{{ share(c.fallback_late, o.frames) }}</td><td class="muted">motion would have been late (GPU too slow)</td></tr>
          <tr :class="{ dim: !c.pairs_missing }"><td>Pairs missing</td><td class="num">{{ num(c.pairs_missing) }}</td><td class="num">{{ share(c.pairs_missing, o.frames) }}</td><td class="muted">an input picture was not there in time</td></tr>
        </tbody>
      </table>
      <p class="note">All counters, with the process metrics: <a href="/metrics" target="_blank">/metrics</a> (Prometheus).</p>
    </div>
  </template>
</template>
