#!/bin/bash
# Igual que «Compilar en Mac», pero además pasa todos los tests (tarda unos minutos más).
cd "$(dirname "$0")" || exit 1
exec "./Compilar en Mac.command" --tests
