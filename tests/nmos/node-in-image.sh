#!/usr/bin/env bash
# Runs the node from the container image with the caller's environment, for tests/nmos/amwa.sh:
#   FRC_IMAGE=mxl-frc:ci tests/nmos/amwa.sh off tests/nmos/node-in-image.sh
# Host network (the testing tool and the registry reach the node's ports), the MXL root and the
# state directory at the same paths, the caller's uid. SIGTERM reaches the node (docker run
# forwards it), so the deregistration check works. No GPU: the converter blends on the CPU.
set -euo pipefail
args=(--rm --init --network host --user "$(id -u):$(id -g)")
for v in NMOS_SEED NMOS_HOST_ADDRESS NMOS_PORT NMOS_REGISTRY_ADDRESS NMOS_REGISTRY_PORT NMOS_DNS_SD WEB_PORT HOST_ID \
         MXL_DOMAIN_SCAN_PATH MXL_OUTPUT_DOMAIN_DIR FRC_STATE_DIR MXL_CLEANUP_ON_EXIT; do
    [[ -n "${!v:-}" ]] && args+=(-e "$v")
done
for d in "${MXL_DOMAIN_SCAN_PATH:-}" "${FRC_STATE_DIR:-}"; do
    [[ -n "$d" ]] && args+=(-v "$d:$d")
done
exec docker run "${args[@]}" "${FRC_IMAGE:?set FRC_IMAGE to the image to test}"
