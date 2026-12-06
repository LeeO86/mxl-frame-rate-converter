<script setup>
// The mode (applies at once), the output rate (after a restart), every setting with its source and
// when it applies, and export and import of the settings and the route.
import { computed, reactive, ref } from "vue";
import Segmented from "./Segmented.vue";
import OriginBadge from "./OriginBadge.vue";
import { RATES, api, download } from "../api.js";
import { act, live, loadConfig, putSetting, setting } from "../store.js";

const MODES = [
  { value: "motion", label: "Motion", title: "motion-compensated in-between pictures (GPU)" },
  { value: "blend", label: "Blend", title: "a mix of the two pictures" },
  { value: "nearest", label: "Nearest", title: "the nearest picture, no new pictures" },
];
const mode = computed(() => setting("FRC_MODE"));
const rate = computed(() => setting("FRC_OUTPUT_RATE"));
const running = computed(() => live.status?.output?.format || "");
const rateDiffers = computed(() => rate.value && running.value && !running.value.endsWith(`p${rate.value.value}`));

const drafts = reactive({});
const importText = ref("");
const APPLY = { live: "at once", restart: "restart", flow: "new flow" };

async function save(key) {
  const value = drafts[key];
  if (await putSetting(key, value === "" ? null : value)) delete drafts[key];
}
async function reset(key) {
  if (await putSetting(key, null)) delete drafts[key];
}
async function exportConfig() {
  const doc = await act(() => api.get("/api/v1/config/export"));
  if (doc) download("mxl-frame-rate-converter.json", JSON.stringify(doc, null, 2));
}
async function importConfig() {
  let doc;
  try {
    doc = JSON.parse(importText.value);
  } catch (e) {
    live.actionError = `Not JSON: ${e.message}`;
    return;
  }
  const r = await act(() => api.post("/api/v1/config/import", doc), (res) =>
    res?.restart_required ? "Imported. Some keys or the route take effect after a restart." : "Imported.",
  );
  if (r) {
    importText.value = "";
    await loadConfig();
  }
}
async function readFile(e) {
  const file = e.target.files?.[0];
  if (file) importText.value = await file.text();
}
</script>

<template>
  <div class="grid two">
    <div class="panel">
      <h3>Mode <OriginBadge v-if="mode" :origin="mode.source" /></h3>
      <Segmented
        :options="MODES.map((m) => ({ ...m, disabled: !mode?.editable }))"
        :model-value="mode?.value"
        label="FRC_MODE"
        @update:model-value="(v) => putSetting('FRC_MODE', v)"
      />
      <p class="note">Applies at once. Without a GPU, motion runs as blend.</p>
    </div>
    <div class="panel">
      <h3>Output rate <OriginBadge v-if="rate" :origin="rate.source" /></h3>
      <div class="row tight">
        <select :value="rate?.value" :disabled="!rate?.editable" style="width: 140px" @change="putSetting('FRC_OUTPUT_RATE', $event.target.value)">
          <option v-for="r in RATES" :key="r" :value="r">{{ r }}</option>
        </select>
        <span class="muted small">running: {{ running || "–" }}</span>
      </div>
      <div v-if="rateDiffers" class="warnbox">Restart needed: the saved rate is not the one that runs.</div>
      <p class="note">A new rate is a new output flow, so it takes effect after a restart.</p>
    </div>
  </div>
  <div class="panel">
    <h3>All settings <span class="spacer"></span><span class="muted small" style="text-transform: none; letter-spacing: 0">file: {{ live.config?.file || "–" }}</span></h3>
    <table>
      <thead>
        <tr><th>Setting</th><th>Value</th><th>Default</th><th>Source</th><th>Applies</th><th></th></tr>
      </thead>
      <tbody>
        <tr v-for="e in live.config?.settings || []" :key="e.key">
          <td><code>{{ e.key }}</code></td>
          <td style="min-width: 180px">
            <input
              :value="e.editable ? drafts[e.key] ?? e.value : e.value"
              :readonly="!e.editable"
              :title="e.editable ? '' : 'set by the environment'"
              :class="{ dirty: drafts[e.key] !== undefined }"
              @input="e.editable && (drafts[e.key] = $event.target.value)"
              @keyup.enter="save(e.key)"
            />
          </td>
          <td class="mono muted">{{ e.default === "" ? "–" : e.default }}</td>
          <td><OriginBadge :origin="e.source" all /></td>
          <td class="small">{{ APPLY[e.apply] || e.apply }}</td>
          <td class="nowrap">
            <button v-if="drafts[e.key] !== undefined" class="btn small" @click="save(e.key)">Save</button>
            <button v-else-if="e.source === 'file'" class="btn small secondary" title="back to the default" @click="reset(e.key)">Reset</button>
          </td>
        </tr>
      </tbody>
    </table>
    <p class="note">Keys from the environment (ENV) win and cannot be changed here. Saved keys go to the settings file; "restart" keys take effect at the next start. The README has the meaning of each.</p>
  </div>
  <div class="panel">
    <h3>Export and import</h3>
    <div class="actions" style="justify-content: flex-start; margin-top: 0">
      <button class="btn small" @click="exportConfig">Export</button>
      <input type="file" accept="application/json" style="width: auto" @change="readFile" />
    </div>
    <textarea v-model="importText" rows="5" style="min-height: 100px; margin-top: .6rem" placeholder="paste an export here"></textarea>
    <div class="actions">
      <span class="muted small">Settings and the route. Keys set by the environment are skipped.</span>
      <button class="btn small" :disabled="!importText" @click="importConfig">Import</button>
    </div>
  </div>
</template>
