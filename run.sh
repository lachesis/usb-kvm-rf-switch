#!/usr/bin/env bash
set -euo pipefail

case "${1:-}" in
  monitor-carrier)
    hackrf_transfer \
      -r flipper-carrier-2454.iq \
      -f 2454000000 \
      -s 4000000 \
      -b 3500000 \
      -n 20000000 \
      -l 16 -g 20 \
      2>&1 | tee flipper-carrier-2454.log
    ;;
  validate-carrier)
    hackrf_transfer \
      -r flipper-carrier-2454.iq \
      -f 2454000000 \
      -s 4000000 \
      -b 3500000 \
      -n 60000000 \
      -l 16 -g 20 \
      > flipper-carrier-2454.log 2>&1 &
    capture_pid=$!
    sleep 1
    (cd apps/carrier_test && ../../.venv/bin/ufbt launch) \
      > flipper-carrier-launch.log 2>&1
    .venv/bin/python tools/run_fap_logged.py \
      apps/carrier_test carrier_test \
      --duration 15 \
      --output flipper-carrier-flipper.log \
      --log-only
    wait "$capture_pid"
    ;;
  capture-pc2-long-high)
    hackrf_transfer \
      -r pc2-long-high-2463.iq \
      -f 2463000000 \
      -s 20000000 \
      -b 15000000 \
      -n 600000000 \
      -l 32 -g 30 \
      2>&1 | tee pc2-long-high-2463.log
    ;;
  capture-pc2-long-low)
    hackrf_transfer \
      -r pc2-long-low-2413.iq \
      -f 2413000000 \
      -s 20000000 \
      -b 15000000 \
      -n 600000000 \
      -l 32 -g 30 \
      2>&1 | tee pc2-long-low-2413.log
    ;;
  capture-pc3)
    hackrf_transfer \
      -r pc3-2463-higain.iq \
      -f 2463000000 \
      -s 20000000 \
      -b 15000000 \
      -n 100000000 \
      -l 32 -g 30 \
      2>&1 | tee pc3-2463-higain.log
    ;;
  capture-pc4)
    hackrf_transfer \
      -r pc4-2463-higain.iq \
      -f 2463000000 \
      -s 20000000 \
      -b 15000000 \
      -n 100000000 \
      -l 32 -g 30 \
      2>&1 | tee pc4-2463-higain.log
    ;;
  test-pc-switch)
    (cd apps/pc_switch && ../../.venv/bin/ufbt)
    .venv/bin/python -m unittest discover -s tests -p 'test_kvm_sw.py' -v
    cc -std=c11 -Wall -Wextra -Werror \
      -I apps/pc_switch \
      tests/test_xn297_known_codec.c apps/pc_switch/xn297_known_codec.c \
      -o /tmp/opencode/test-pc-switch-codec
    /tmp/opencode/test-pc-switch-codec
    bash -n run.sh
    ;;
  build-rfnano)
    pio run -d apps/rfnano
    ;;
  flash-rfnano)
    pio run -d apps/rfnano -t upload --upload-port "${2:-/dev/ttyUSB0}"
    ;;
  test-rfnano)
    pio run -d apps/rfnano
    cmp apps/pc_switch/xn297_known_codec.c apps/rfnano/src/xn297_known_codec.c
    cc -std=c11 -Wall -Wextra -Werror \
      -I apps/rfnano/src \
      tests/test_xn297_known_codec.c apps/rfnano/src/xn297_known_codec.c \
      -o /tmp/opencode/test-rfnano-codec
    /tmp/opencode/test-rfnano-codec
    bash -n run.sh
    ;;
  capture-remote-manual-high)
    hackrf_transfer \
      -r remote-manual-high-2463.iq \
      -f 2463000000 \
      -s 20000000 \
      -b 15000000 \
      -n 600000000 \
      -l 32 -g 30 \
      2>&1 | tee remote-manual-high-2463.log
    ;;
  capture-remote-manual-low)
    hackrf_transfer \
      -r remote-manual-low-2413.iq \
      -f 2413000000 \
      -s 20000000 \
      -b 15000000 \
      -n 600000000 \
      -l 32 -g 30 \
      2>&1 | tee remote-manual-low-2413.log
    ;;
  capture-pc-switch-loop-high)
    # Match capture-pc2-long-high so A/B amplitude comparisons are valid.
    hackrf_transfer \
      -r pc-switch-loop-high-2463.iq \
      -f 2463000000 \
      -s 20000000 \
      -b 15000000 \
      -n 600000000 \
      -l 32 -g 30 \
      2>&1 | tee pc-switch-loop-high-2463.log
    ;;
  capture-pc-switch-loop-low)
    # Match capture-pc2-long-low so A/B amplitude comparisons are valid.
    hackrf_transfer \
      -r pc-switch-loop-low-2413.iq \
      -f 2413000000 \
      -s 20000000 \
      -b 15000000 \
      -n 600000000 \
      -l 32 -g 30 \
      2>&1 | tee pc-switch-loop-low-2413.log
    ;;
  validate-pc-switch-high)
    (cd apps/pc_switch && ../../.venv/bin/ufbt launch) \
      > pc-switch-high-launch.log 2>&1
    hackrf_transfer \
      -r pc-switch-high-2463.iq \
      -f 2463000000 \
      -s 20000000 \
      -b 15000000 \
      -n 160000000 \
      -l 16 -g 20 \
      > pc-switch-high-2463.log 2>&1 &
    capture_pid=$!
    sleep 1
    ./kvm-sw --device flipper 1 > pc-switch-high-command.log 2>&1
    wait "$capture_pid"
    ;;
  validate-pc-switch-low)
    (cd apps/pc_switch && ../../.venv/bin/ufbt launch) \
      > pc-switch-low-launch.log 2>&1
    hackrf_transfer \
      -r pc-switch-low-2413.iq \
      -f 2413000000 \
      -s 20000000 \
      -b 15000000 \
      -n 160000000 \
      -l 16 -g 20 \
      > pc-switch-low-2413.log 2>&1 &
    capture_pid=$!
    sleep 1
    ./kvm-sw --device flipper 1 > pc-switch-low-command.log 2>&1
    wait "$capture_pid"
    ;;
  launch-pc-switch)
    (cd apps/pc_switch && ../../.venv/bin/ufbt launch)
    ;;
  kvm-sw)
    shift
    ./kvm-sw "$@"
    ;;
  validate-pc1)
    hackrf_transfer \
      -r flipper-pc1-2454.iq \
      -f 2454000000 \
      -s 4000000 \
      -b 3500000 \
      -n 60000000 \
      -l 16 -g 20 \
      > flipper-pc1-2454.log 2>&1 &
    capture_pid=$!
    sleep 1
    (cd apps/xn297_tx && ../../.venv/bin/ufbt launch) \
      > flipper-pc1-launch.log 2>&1
    .venv/bin/python tools/run_fap_logged.py \
      apps/xn297_tx xn297_tx \
      --duration 15 \
      --output flipper-pc1-flipper.log \
      --log-only
    wait "$capture_pid"
    ;;
  *)
    echo "Usage: $0 monitor-carrier|validate-carrier|capture-pc2-long-high|capture-pc2-long-low|capture-pc3|capture-pc4|test-pc-switch|build-rfnano|flash-rfnano|test-rfnano|capture-remote-manual-high|capture-remote-manual-low|capture-pc-switch-loop-high|capture-pc-switch-loop-low|validate-pc-switch-high|validate-pc-switch-low|launch-pc-switch|kvm-sw|validate-pc1" >&2
    exit 2
    ;;
esac
