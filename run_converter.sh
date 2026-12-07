#!/usr/bin/env bash
# ─────────────────────────────────────────────────────────────
#  HTML → APK Builder  |  run_converter.sh
#  Developed by SANTHOSH A
# ─────────────────────────────────────────────────────────────

set -e
cd -- "$(dirname -- "$0")"

echo ""
echo "╔══════════════════════════════════════════════════════════╗"
echo "║            HTML → APK Builder                           ║"
echo "║            Developed by SANTHOSH A                      ║"
echo "╚══════════════════════════════════════════════════════════╝"
echo ""

# ── Check Python ───────────────────────────────────────────────
if ! command -v python3 &>/dev/null; then
    echo "[ERROR] python3 not found. Install Python 3.10+ first."
    exit 1
fi

# ── Check input HTML ───────────────────────────────────────────
if [ ! -f "input_project/index.html" ]; then
    echo "[ERROR] Missing: input_project/index.html"
    echo "Please place your HTML file in the input_project/ folder."
    exit 1
fi

# ── Run ────────────────────────────────────────────────────────
python3 converter.py
