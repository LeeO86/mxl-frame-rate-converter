<script setup>
// Where a setting comes from (GET /api/v1/config `source`): environment (read-only), file, or default (shown with `all`).
defineProps({
  origin: { type: String, default: "default" },
  all: { type: Boolean, default: false },
});
const ORIGIN = { environment: "ENV", file: "FILE", default: "DEFAULT" };
const CLASS = { environment: "env", file: "file", default: "default" };
</script>

<template>
  <span v-if="all || origin !== 'default'" class="badge" :class="CLASS[origin]" :title="origin === 'environment' ? 'set by an environment variable: read-only here' : ''">{{ ORIGIN[origin] || origin }}</span>
</template>
