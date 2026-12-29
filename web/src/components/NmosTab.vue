<script setup>
// The NMOS node: registration, ids, the receiver's connection (the routed input) and the sender's flow.
import { computed } from "vue";
import Pill from "./Pill.vue";
import IdCode from "./IdCode.vue";
import { live, setting } from "../store.js";

const n = computed(() => live.status?.nmos);
const info = computed(() => live.info || {});
const route = computed(() => live.status?.input?.route || {});
const port = computed(() => setting("NMOS_PORT")?.value || "3352");
const host = computed(() => setting("NMOS_HOST_ADDRESS")?.value || location.hostname);
const base = computed(() => `http://${host.value}:${port.value}`);
const registered = computed(() => {
  if (!n.value?.enabled) return { text: "NMOS off", kind: "neutral" };
  if (!n.value.registry) return { text: "no registry", kind: "neutral" };
  return n.value.registered ? { text: "registered", kind: "ok" } : { text: "not registered", kind: "warn" };
});
</script>

<template>
  <div v-if="!n" class="panel empty">No status yet.</div>
  <template v-else>
    <div class="grid two">
      <div class="panel">
        <h3>Node <span class="spacer"></span><Pill v-bind="registered" /></h3>
        <dl class="kv">
          <dt>Label</dt>
          <dd>{{ setting("NMOS_LABEL")?.value || setting("HOST_ID")?.value || "–" }}</dd>
          <dt>Node id</dt>
          <dd><code>{{ info.node_id }}</code></dd>
          <dt>Device id</dt>
          <dd><code>{{ info.device_id }}</code></dd>
          <dt>Address</dt>
          <dd>{{ host }}:{{ port }} <span class="muted small">(node and connection API)</span></dd>
          <dt>Registry</dt>
          <dd>{{ n.registry || "none: not registered" }}</dd>
          <dt>Activations</dt>
          <dd>{{ n.activations }}</dd>
          <dt>Seed</dt>
          <dd>
            <code>{{ setting("NMOS_SEED")?.value || `${setting("HOST_ID")?.value || "host"}-frc` }}</code>
            <span v-if="!setting('NMOS_SEED')?.value" class="muted small">(default: HOST_ID + "-frc")</span>
          </dd>
        </dl>
        <div class="note">
          Raw resources: <a :href="`${base}/x-nmos/node/v1.3/self`" target="_blank" rel="noopener">self</a> ·
          <a :href="`${base}/x-nmos/node/v1.3/receivers`" target="_blank" rel="noopener">receivers</a> ·
          <a :href="`${base}/x-nmos/node/v1.3/senders`" target="_blank" rel="noopener">senders</a> ·
          <a :href="`${base}/x-nmos/node/v1.3/flows`" target="_blank" rel="noopener">flows</a>
        </div>
      </div>
      <div class="panel">
        <h3>How routing works</h3>
        <p class="note" style="margin-top: 0">
          The node has one receiver, <strong>FRC In Video</strong>, and one sender, <strong>FRC Out Video</strong>, both with the MXL transport
          (BCP-007-03). A controller activates a sender's <code>mxl_domain_id</code> and <code>mxl_flow_id</code> on the receiver (IS-05 v1.2); the
          route is saved in <code>routes.json</code> and comes back after a restart. The receiver takes 1080p at 23.98 … 60 and 1080i50 or
          1080i59.94. The ids come from <code>NMOS_SEED</code> and do not change. This page has no source picker.
        </p>
      </div>
    </div>
    <div class="panel">
      <h3>Receiver and sender</h3>
      <table>
        <thead>
          <tr><th>Kind</th><th>Label</th><th>Id</th><th>Domain</th><th>Flow</th><th>State</th><th></th></tr>
        </thead>
        <tbody>
          <tr :class="{ dim: !route.enable }">
            <td>receiver</td>
            <td>FRC In Video</td>
            <td><IdCode :id="info.receiver_id" /></td>
            <td><IdCode :id="route.enable ? route.domain_id : null" /></td>
            <td><IdCode :id="route.enable ? route.flow_id : null" /></td>
            <td>{{ route.enable ? live.status.input.state.replace("_", " ") : "not routed" }}</td>
            <td class="small"><a :href="`${base}/x-nmos/connection/v1.2/single/receivers/${info.receiver_id}/active`" target="_blank" rel="noopener">active</a></td>
          </tr>
          <tr>
            <td>sender</td>
            <td>FRC Out Video</td>
            <td><IdCode :id="info.sender_id" /></td>
            <td><IdCode :id="live.status.output.domain_id" /></td>
            <td><IdCode :id="live.status.output.flow_id" /></td>
            <td>{{ live.status.output.writing ? `writing ${live.status.output.format}` : live.status.output.enabled === false ? "off by NMOS" : "not writing" }}</td>
            <td class="small"><a :href="`${base}/x-nmos/connection/v1.2/single/senders/${info.sender_id}/active`" target="_blank" rel="noopener">active</a></td>
          </tr>
        </tbody>
      </table>
      <p class="note">Hover an id for all of it. The input sender id is the one the controller gave: <IdCode :id="route.sender_id || null" />.</p>
    </div>
  </template>
</template>
