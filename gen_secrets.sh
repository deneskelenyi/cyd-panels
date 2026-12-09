#!/bin/bash
# Generate secrets.h for a sketch from .env
# Usage: ./gen_secrets.sh <sketch_dir>
set -e
cd "$(dirname "$0")"
SKETCH="${1:?usage: ./gen_secrets.sh <sketch_dir>}"
set -a; source ./.env; set +a
cat > "$SKETCH/secrets.h" <<EOF
// GENERATED from .env - do not edit, do not commit
#pragma once
#define WIFI_SSID "$WIFI_SSID"
#define WIFI_PASSWORD "$WIFI_PASSWORD"
#define HA_URL "$HA_URL"
#define HA_TOKEN "$HA_TOKEN"
EOF
echo "wrote $SKETCH/secrets.h"
