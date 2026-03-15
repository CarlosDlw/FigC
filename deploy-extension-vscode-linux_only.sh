#!/usr/bin/env bash
set -e

# Build fig binary
echo "==> Building fig..."
make -C src

# Build extension
echo "==> Compiling extension..."
cd editors/code
npm run compile

# Package and install
EXT_DIR="$HOME/.vscode/extensions/figc.figc-lang-0.1.0"
echo "==> Installing extension to $EXT_DIR..."
rm -rf "$EXT_DIR"
mkdir -p "$EXT_DIR"
cp -r package.json language-configuration.json out syntaxes "$EXT_DIR/"
[ -d node_modules ] && cp -r node_modules "$EXT_DIR/"

echo ""
echo "Done! Reload VS Code window (Ctrl+Shift+P -> Developer: Reload Window)"
