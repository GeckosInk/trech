#!/usr/bin/env bash
# Validation suite orchestrator.
#
# Builds the engine if needed, runs the scenarios the validation cases consume,
# then invokes the Python validation runner, which writes
# docs/validation/validation_report.{md,json}.
#
# Env overrides:
#   BUILD_PRESET    (default: dev)            CMake preset to use
#   RUNS_DIR        (default: build/${BUILD_PRESET})
#   N_EVENTS_VIZ    (default: 60)             events for the viz refraction demo
#   N_EVENTS_CYCLE  (default: 5)              events for the nuclear cycle scenario
#   N_EVENTS_GOW    (default: 4000)           events for the glass-of-water optics validation
#   N_EVENTS_VARIED (default: 800)            events for the anti-degeneration varied-beam run
#   N_EVENTS_H2O    (default: 50)             events for the h2o_fluid brine regression run
#   N_EVENTS_PASCAL (default: 2400)           ticks for the Pascal's-principle scenario
#   N_EVENTS_OSMOTIC(default: 6000)           ticks for the osmosis scenario
#   N_EVENTS_EFFLUX (default: 6000)           ticks for the membrane-efflux scenario
#   beaker_water_n_pentane always uses 60 one-minute observer ticks
#   lava_lamp owns its duration/tick parameters; validation also refines parcels and physics step
#   N_EVENTS_H2O_CYCLE(default: 3000)         ticks for H2O electrolysis + inverse combustion
#   N_EVENTS_MOLECULE(default: 2000)          ticks for the H2O single-molecule MD
#   N_EVENTS_CLUSTER(default: 4000)           ticks for the H2O cluster-fluid MD
#   N_EVENTS_BULK   (default: 2500)           ticks for the H2O bulk-water MD (slow)
#   N_EVENTS_DIFFUSION_T (default: 8100)      ticks for the H2O D(T) temperature sweep (slow)
#   N_EVENTS_ANALYTIC (default: 20000)        events for the Beer-Lambert analytic cross-check
#   N_EVENTS_CSDA   (default: 5000)           protons for the CSDA-range analytic cross-check
#   N_EVENTS_PHOTO_FRACTION (default: 20000)  gammas for the photo-fraction analytic cross-check
#                                             (also used per energy by its 10-100 keV sweep)
#   N_EVENTS_COMPTON (default: 20000)  gammas for the Klein-Nishina Compton-transfer cross-check
#   N_EVENTS_PAIR (default: 50000)  gammas per pair-production branching run (10 MeV + sweep)
#   REPORT_MD       (default: docs/validation/validation_report.md)
#   REPORT_JSON     (default: docs/validation/validation_report.json)
#   REPORT_GOW_MD   (default: docs/validation/validation_glass_of_water.md)
#   REPORT_GOW_JSON (default: docs/validation/validation_glass_of_water.json)
#   REPORT_OPTICS_MD / REPORT_OPTICS_JSON / REPORT_OPTICS_TXT (optional optics report paths)
#   REPORT_GOW_TXT  (default: docs/validation/benchmarks/validation_glass_of_water.txt)
#   STRICT_CONFIG   (default: 1)              every scenario run passes --strict-config, so a
#                                             config key the engine never reads, or an onInit
#                                             override path it did not apply, stops the suite;
#                                             set to 0 to downgrade them to warnings
#   TRECH_ML_PYTHON (default: the build cache value, else build/render-venv) interpreter for
#                   every Python step; it must import numpy
#   SKIP_BUILD      (default: 0)              set to 1 to skip the build step
#   SKIP_FIELD_GATE (default: 0)              set to 1 to skip the lattice/field-evolution gate:
#                                             CTest trech_lattice_continuum, trech_field_evolution*
#                                             (incl. the on/off invariant) must pass before any run
#   SKIP_SCENARIOS  (default: 0)              set to 1 to skip running scenarios
#   SKIP_GOW        (default: 0)              set to 1 to skip the glass-of-water validator
#   SKIP_H2O        (default: 0)              set to 1 to skip the h2o_fluid regression run
#   SKIP_FLUID      (default: 0)              set to 1 to skip the pascal/osmotic/gas-compression/glass-tumbler/glass-vessel runs
#   SKIP_BULK       (default: 0)              set to 1 to skip the slow bulk-water MD (~4.3 min)
#   SKIP_DIFFUSION_T(default: 0)              set to 1 to skip the slow D(T) sweep (~20 min)
#   SKIP_MR         (default: 0)              set to 1 to skip the magnetic-resonance run
#   N_EVENTS_MR     (default: 236)            ticks for the magnetic-resonance sweep+FID
#   SKIP_MR_TISSUES (default: 0)              set to 1 to skip the Stage-2 tissue-contrast driver
#   N_EVENTS_MR_TISSUES (default: 4000)       water-reference excitation events (others scale by N_H)
#   SKIP_MR_IMAGING (default: 0)              set to 1 to skip the Stage-3 1D imaging run
#   N_EVENTS_MR_IMAGING (default: 200)        clock events for the imaging phantom
#   SKIP_MR_BRAIN   (default: 0)              set to 1 to skip the Stage-4 2D brain-image driver (needs numpy)
#   SKIP_SURROGATE  (default: 0)              set to 1 to skip ridge re-export + surrogate demo
#   RIDGE_MODEL     (default: data/optics_surrogate_ridge.json)  ridge model export path
#   REFRACTION_MODEL (default: data/optics_refraction.json)  refractive-index model export path
#   PUBCHEM_CACHE   (default: ${RUNS_DIR}/pubchem_cache) build-local PubChem cache
#   PUBCHEM_MODE    (default: refresh) cache-only reads selected cache without network;
#                   missing/invalid inputs fail before builds or scenario output removal
#   PUBCHEM_SNAPSHOT (cache-only only) pinned trech_pubchem_input_snapshot_v1 manifest; any
#                   selected record whose bytes differ fails before builds. Cache-only runs
#                   record the inputs they read in ${RUNS_DIR}/pubchem_input_snapshot.json;
#                   refresh runs pin the records their runs read there just before grading

set -euo pipefail

BUILD_PRESET="${BUILD_PRESET:-dev}"
RUNS_DIR="${RUNS_DIR:-build/${BUILD_PRESET}}"
N_EVENTS_VIZ="${N_EVENTS_VIZ:-60}"
N_EVENTS_CYCLE="${N_EVENTS_CYCLE:-5}"
N_EVENTS_GOW="${N_EVENTS_GOW:-4000}"
N_EVENTS_VARIED="${N_EVENTS_VARIED:-800}"
N_EVENTS_H2O="${N_EVENTS_H2O:-50}"
N_EVENTS_PASCAL="${N_EVENTS_PASCAL:-2400}"
N_EVENTS_OSMOTIC="${N_EVENTS_OSMOTIC:-6000}"
N_EVENTS_EFFLUX="${N_EVENTS_EFFLUX:-6000}"
N_EVENTS_H2O_CYCLE="${N_EVENTS_H2O_CYCLE:-3000}"
N_EVENTS_MOLECULE="${N_EVENTS_MOLECULE:-2000}"
N_EVENTS_CLUSTER="${N_EVENTS_CLUSTER:-4000}"
N_EVENTS_BULK="${N_EVENTS_BULK:-2500}"
N_EVENTS_GLASS="${N_EVENTS_GLASS:-641}"
N_EVENTS_DIFFUSION_T="${N_EVENTS_DIFFUSION_T:-8100}"
N_EVENTS_ANALYTIC="${N_EVENTS_ANALYTIC:-20000}"
N_EVENTS_CSDA="${N_EVENTS_CSDA:-5000}"
N_EVENTS_PHOTO_FRACTION="${N_EVENTS_PHOTO_FRACTION:-20000}"
N_EVENTS_COMPTON="${N_EVENTS_COMPTON:-20000}"
N_EVENTS_PAIR="${N_EVENTS_PAIR:-50000}"
REPORT_MD="${REPORT_MD:-docs/validation/validation_report.md}"
REPORT_JSON="${REPORT_JSON:-docs/validation/validation_report.json}"
REPORT_GOW_MD="${REPORT_GOW_MD:-docs/validation/validation_glass_of_water.md}"
REPORT_GOW_JSON="${REPORT_GOW_JSON:-docs/validation/validation_glass_of_water.json}"
REPORT_GOW_TXT="${REPORT_GOW_TXT:-docs/validation/benchmarks/validation_glass_of_water.txt}"
REPORT_OPTICS_MD="${REPORT_OPTICS_MD:-docs/validation/validation_optics_surrogate.md}"
REPORT_OPTICS_JSON="${REPORT_OPTICS_JSON:-docs/validation/validation_optics_surrogate.json}"
REPORT_OPTICS_TXT="${REPORT_OPTICS_TXT:-docs/validation/benchmarks/validation_optics_surrogate.txt}"
STRICT_CONFIG="${STRICT_CONFIG:-1}"
SKIP_BUILD="${SKIP_BUILD:-0}"
SKIP_SCENARIOS="${SKIP_SCENARIOS:-0}"
SKIP_GOW="${SKIP_GOW:-0}"
SKIP_H2O="${SKIP_H2O:-0}"
SKIP_FLUID="${SKIP_FLUID:-0}"
SKIP_BULK="${SKIP_BULK:-0}"
SKIP_GLASS="${SKIP_GLASS:-0}"
SKIP_DIFFUSION_T="${SKIP_DIFFUSION_T:-0}"
SKIP_SURROGATE="${SKIP_SURROGATE:-0}"
RIDGE_MODEL="${RIDGE_MODEL:-data/optics_surrogate_ridge.json}"
REFRACTION_MODEL="${REFRACTION_MODEL:-data/optics_refraction.json}"
PUBCHEM_CACHE="${PUBCHEM_CACHE:-${RUNS_DIR}/pubchem_cache}"
PUBCHEM_MODE="${PUBCHEM_MODE:-refresh}"
PUBCHEM_SNAPSHOT="${PUBCHEM_SNAPSHOT:-}"

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "${ROOT}"

case "${PUBCHEM_MODE}" in
  refresh|cache-only) ;;
  *) echo "error: PUBCHEM_MODE must be refresh or cache-only (got '${PUBCHEM_MODE}')." >&2; exit 2 ;;
esac
if [[ -n "${PUBCHEM_SNAPSHOT}" && "${PUBCHEM_MODE}" != "cache-only" ]]; then
  echo "error: PUBCHEM_SNAPSHOT pins cached inputs and requires PUBCHEM_MODE=cache-only." >&2
  exit 2
fi
SNAPSHOT_ARGS=()
if [[ -n "${PUBCHEM_SNAPSHOT}" ]]; then
  SNAPSHOT_ARGS=(--snapshot "${PUBCHEM_SNAPSHOT}")
fi

# One Python for every step: the ML interpreter the build was configured with
# (TRECH_ML_PYTHON, which CMake already requires to import torch + numpy).
# Override with TRECH_ML_PYTHON=...; it must import numpy.
if [[ -z "${TRECH_ML_PYTHON:-}" && -f "build/${BUILD_PRESET}/CMakeCache.txt" ]]; then
  TRECH_ML_PYTHON="$(sed -n "s/^TRECH_ML_PYTHON:[A-Z]*=//p" "build/${BUILD_PRESET}/CMakeCache.txt")"
fi
if [[ -z "${TRECH_ML_PYTHON:-}" && -x "${ROOT}/build/render-venv/bin/python" ]]; then
  TRECH_ML_PYTHON="${ROOT}/build/render-venv/bin/python"
fi
PY="${TRECH_ML_PYTHON:-python3}"
if ! "${PY}" -c "import numpy" >/dev/null 2>&1; then
  echo "error: ${PY} cannot import numpy; set TRECH_ML_PYTHON to the ML interpreter (see README)." >&2
  exit 2
fi

prepare_pubchem() {
  if [[ "${PUBCHEM_MODE}" == "cache-only" ]]; then
    PYTHONPATH="${ROOT}/tools/validation:${PYTHONPATH:-}" "${PY}" -m trech_validation.pubchem_inputs \
      --cache-dir "${PUBCHEM_CACHE}" ${SNAPSHOT_ARGS[@]+"${SNAPSHOT_ARGS[@]}"} "$@"
  else
    PYTHONPATH="${ROOT}/tools/pubchem:${PYTHONPATH:-}" "${PY}" -m trech_pubchem fetch \
      --cache-dir "${PUBCHEM_CACHE}" --no-png "$@"
  fi
}

# Every PubChem-backed scenario currently belongs to the fluid/chemistry block.
# Check the full selected input set before any expensive build or run mutation.
if [[ "${PUBCHEM_MODE}" == "cache-only" && "${SKIP_SCENARIOS}" != "1" && "${SKIP_FLUID}" != "1" ]]; then
  echo "==> Checking cached PubChem inputs (network disabled for PubChem)"
  prepare_pubchem --all --write-snapshot "${RUNS_DIR}/pubchem_input_snapshot.json"
fi

SKIP_FIELD_GATE="${SKIP_FIELD_GATE:-0}"
if [[ "${SKIP_BUILD}" != "1" ]]; then
  echo "==> Building (preset=${BUILD_PRESET})"
  cmake --build --preset "${BUILD_PRESET}" --target trech >/dev/null
  if [[ "${SKIP_FIELD_GATE}" != "1" ]]; then
    cmake --build --preset "${BUILD_PRESET}" --target test_lattice_continuum test_field_evolution >/dev/null
  fi
fi

TRECH_BIN="${RUNS_DIR}/trech"
if [[ ! -x "${TRECH_BIN}" ]]; then
  echo "error: trech binary not found at ${TRECH_BIN}; build the project first." >&2
  exit 2
fi

# Gate: the engine's lattice methods and field arbitration (exact and analytic anchors, held
# walls, cross-run state) and the invariant that the lamp's and furnace's own emits do not change
# with their companion's ctx.evolveField on or off. A failure stops the suite before any run.
if [[ "${SKIP_FIELD_GATE}" != "1" ]]; then
  echo "==> Field-evolution gate (CTest)"
  ctest --test-dir "${RUNS_DIR}" -R '^trech_(lattice_continuum|field_evolution.*)$' -j 4 \
    --output-on-failure >/dev/null || {
    echo "error: the lattice/field-evolution gate failed; rerun: ctest --test-dir ${RUNS_DIR} -R '^trech_(lattice_continuum|field_evolution.*)\$' --output-on-failure" >&2
    exit 1
  }
fi

case "${STRICT_CONFIG}" in
  1) TRECH_RUN_FLAGS=(--strict-config); MR_STRICT_FLAG=--strict-config ;;
  0) TRECH_RUN_FLAGS=(); MR_STRICT_FLAG=--no-strict-config ;;
  *) echo "error: STRICT_CONFIG must be 0 or 1 (got '${STRICT_CONFIG}')." >&2; exit 2 ;;
esac
# Scenario runs discard their output, so keep the suite's own stderr on fd 3 and
# each run's stderr in a log: a refused or failed run names itself and shows the
# engine's reason before `set -e` stops the suite.
exec 3>&2
TRECH_RUN_LOG="${RUNS_DIR}/validation_suite_last_run.stderr"
trech_run() {
  local status=0
  # The experiment path must directly follow `run`; options come after it.
  "${TRECH_BIN}" run "$1" ${TRECH_RUN_FLAGS[@]+"${TRECH_RUN_FLAGS[@]}"} "${@:2}" 2>"${TRECH_RUN_LOG}" || status=$?
  if [[ "${status}" != "0" ]]; then
    echo "error: trech run $1 exited with status ${status}; last stderr lines (${TRECH_RUN_LOG}):" >&3
    tail -n 5 "${TRECH_RUN_LOG}" >&3
  fi
  return "${status}"
}

if [[ "${SKIP_SCENARIOS}" != "1" ]]; then
  echo "==> Running scenarios"

  echo "  - viz_refraction_demo (primary run)"
  rm -rf "${RUNS_DIR}/out_viz_refraction"
  trech_run examples/scenarios/viz_refraction_demo/viz_refraction_demo.js \
    --events "${N_EVENTS_VIZ}" \
    --output "${RUNS_DIR}/out_viz_refraction" >/dev/null 2>&1

  echo "  - viz_refraction_demo (replay run, same seed)"
  rm -rf "${RUNS_DIR}/out_viz_refraction_replay"
  trech_run examples/scenarios/viz_refraction_demo/viz_refraction_demo.js \
    --events "${N_EVENTS_VIZ}" \
    --output "${RUNS_DIR}/out_viz_refraction_replay" >/dev/null 2>&1

  echo "  - config_nitrogen_carbon_cycle"
  rm -rf "${RUNS_DIR}/out_nitrogen_cycle"
  trech_run examples/scenarios/config_nitrogen_carbon_cycle/config_nitrogen_carbon_cycle.js \
    --events "${N_EVENTS_CYCLE}" \
    --output "${RUNS_DIR}/out_nitrogen_cycle" >/dev/null 2>&1

  echo "  - cnt_band_structure (Vostok: CNT electronic structure, fast)"
  rm -rf "${RUNS_DIR}/out_cnt_band_structure"
  trech_run examples/scenarios/cnt_band_structure/cnt_band_structure.js \
    --events 5 \
    --output "${RUNS_DIR}/out_cnt_band_structure" >/dev/null 2>&1

  echo "  - cnt_logic_gates (Vostok: CNTFET logic gates + circuit truth tables, fast)"
  rm -rf "${RUNS_DIR}/out_cnt_logic_gates"
  trech_run examples/scenarios/cnt_logic_gates/cnt_logic_gates.js \
    --events 8 \
    --output "${RUNS_DIR}/out_cnt_logic_gates" >/dev/null 2>&1

  if [[ "${SKIP_MR:-0}" != "1" ]]; then
    echo "  - magnetic_resonance (Stage-1 NMR: discovered Larmor + Geant4 proton density, fast)"
    rm -rf "${RUNS_DIR}/out_mr"
    trech_run examples/scenarios/testscenario_magnetic_resonance/testscenario_magnetic_resonance.js \
      --events "${N_EVENTS_MR:-236}" \
      --output "${RUNS_DIR}/out_mr" >/dev/null 2>&1
  fi

  if [[ "${SKIP_MR_TISSUES:-0}" != "1" ]]; then
    echo "  - magnetic_resonance_tissues (Stage-2: REAL per-tissue photon contrast, ~20s)"
    "${PY}" "${ROOT}/scripts/run_magnetic_resonance_tissues.py" \
      --binary "${TRECH_BIN}" --runs-dir "${RUNS_DIR}" "${MR_STRICT_FLAG}" \
      --base-events "${N_EVENTS_MR_TISSUES:-4000}" >/dev/null 2>&1
  fi

  if [[ "${SKIP_MR_IMAGING:-0}" != "1" ]]; then
    echo "  - magnetic_resonance_imaging (Stage-3: 1D frequency-encoded image line, fast)"
    rm -rf "${RUNS_DIR}/out_mr_imaging"
    trech_run examples/scenarios/testscenario_magnetic_resonance_imaging/testscenario_magnetic_resonance_imaging.js \
      --events "${N_EVENTS_MR_IMAGING:-200}" \
      --output "${RUNS_DIR}/out_mr_imaging" >/dev/null 2>&1
  fi

  if [[ "${SKIP_MR_BRAIN:-0}" != "1" ]]; then
    echo "  - magnetic_resonance_brain (Stage-4: 2D brain MRI image, needs numpy)"
    "${PY}" "${ROOT}/scripts/run_magnetic_resonance_brain.py" \
      --binary "${TRECH_BIN}" --runs-dir "${RUNS_DIR}" "${MR_STRICT_FLAG}" >/dev/null 2>&1
  fi

  echo "  - analytic_beer_lambert (classical formula vs Geant4 MC, fast)"
  rm -rf "${RUNS_DIR}/out_analytic_beer_lambert"
  trech_run examples/scenarios/analytic_beer_lambert/analytic_beer_lambert.js \
    --events "${N_EVENTS_ANALYTIC}" \
    --output "${RUNS_DIR}/out_analytic_beer_lambert" >/dev/null 2>&1

  echo "  - geometry_procedural_assembly (per-volume event-deposit shape over 19 scored volumes, fast)"
  rm -rf "${RUNS_DIR}/out_geometry_procedural_assembly"
  trech_run examples/scenarios/geometry_procedural_assembly/geometry_procedural_assembly.js \
    --output "${RUNS_DIR}/out_geometry_procedural_assembly" >/dev/null 2>&1

  echo "  - geometry_refusal_guard (geometry.refuseOn: clean run + injected-defect refusal, fast)"
  rm -rf "${RUNS_DIR}/out_geometry_refusal_clean" "${RUNS_DIR}/out_geometry_refusal_injected"
  trech_run examples/scenarios/geometry_refusal_guard/geometry_refusal_guard.js \
    --output "${RUNS_DIR}/out_geometry_refusal_clean" >/dev/null 2>&1
  # The injected run must be refused (exit 1 by design); record the status for
  # geometry_refusal_guard_refuses_defects instead of aborting the suite.
  refusal_status=0
  "${TRECH_BIN}" run examples/scenarios/geometry_refusal_guard/geometry_refusal_guard.js \
    ${TRECH_RUN_FLAGS[@]+"${TRECH_RUN_FLAGS[@]}"} --param inject_defects=true \
    --output "${RUNS_DIR}/out_geometry_refusal_injected" >/dev/null 2>&1 || refusal_status=$?
  mkdir -p "${RUNS_DIR}/out_geometry_refusal_injected"
  echo "${refusal_status}" > "${RUNS_DIR}/out_geometry_refusal_injected/suite_exit_status.txt"

  echo "  - hooks_track_ledger (onTrackStart/onTrackEnd contract over Geant4 tracks, fast)"
  rm -rf "${RUNS_DIR}/out_hooks_track_ledger"
  trech_run examples/scenarios/hooks_track_ledger/hooks_track_ledger.js \
    --output "${RUNS_DIR}/out_hooks_track_ledger" >/dev/null 2>&1

  echo "  - hooks_track_ledger traced (engine trace reference: one run and a two-batch lab session)"
  rm -rf "${RUNS_DIR}/out_trace_reference_run" "${RUNS_DIR}/out_trace_reference_lab"
  trech_run examples/scenarios/hooks_track_ledger/hooks_track_ledger.js \
    --trace summary --output "${RUNS_DIR}/out_trace_reference_run" >/dev/null 2>&1
  printf '%s\n' '{"action":"simulate","events":2}' '{"action":"simulate","events":3}' '{"action":"quit"}' \
    > "${RUNS_DIR}/trace_reference_lab_commands.jsonl"
  "${TRECH_BIN}" lab examples/scenarios/hooks_track_ledger/hooks_track_ledger.js \
    --commands "${RUNS_DIR}/trace_reference_lab_commands.jsonl" --trace summary \
    --output "${RUNS_DIR}/out_trace_reference_lab" >/dev/null 2>&1

  echo "  - analytic_csda_range (Geant4 stopping power -> CSDA range vs measured track length, fast)"
  rm -rf "${RUNS_DIR}/out_analytic_csda"
  trech_run examples/scenarios/analytic_csda_range/analytic_csda_range.js \
    --events "${N_EVENTS_CSDA}" \
    --output "${RUNS_DIR}/out_analytic_csda" >/dev/null 2>&1

  echo "  - analytic_photo_fraction (Geant4 cross-section branching vs measured first-interaction fraction, fast)"
  rm -rf "${RUNS_DIR}/out_analytic_photo_fraction"
  trech_run examples/scenarios/analytic_photo_fraction/analytic_photo_fraction.js \
    --events "${N_EVENTS_PHOTO_FRACTION}" \
    --output "${RUNS_DIR}/out_analytic_photo_fraction" >/dev/null 2>&1

  echo "  - analytic_photo_fraction energy sweep (10/20/30/50/100 keV, fast)"
  for PF_KEV in 10 20 30 50 100; do
    PF_MEV="$(awk -v k="${PF_KEV}" 'BEGIN { printf "%.3f", k / 1000.0 }')"
    rm -rf "${RUNS_DIR}/out_analytic_photo_fraction_e${PF_KEV}keV"
    trech_run examples/scenarios/analytic_photo_fraction/analytic_photo_fraction.js \
      --events "${N_EVENTS_PHOTO_FRACTION}" --param "energy_mev=${PF_MEV}" \
      --output "${RUNS_DIR}/out_analytic_photo_fraction_e${PF_KEV}keV" >/dev/null 2>&1
  done

  echo "  - analytic_compton_transfer (Klein-Nishina <T>/E + Compton edge vs Geant4 first-Compton transfer, fast)"
  rm -rf "${RUNS_DIR}/out_analytic_compton"
  trech_run examples/scenarios/analytic_compton_transfer/analytic_compton_transfer.js \
    --events "${N_EVENTS_COMPTON}" \
    --output "${RUNS_DIR}/out_analytic_compton" >/dev/null 2>&1

  echo "  - analytic_pair_production (Geant4 sigma_conv/sigma_total vs measured first-conversion fraction, 10 MeV, fast)"
  rm -rf "${RUNS_DIR}/out_analytic_pair"
  trech_run examples/scenarios/analytic_pair_production/analytic_pair_production.js \
    --events "${N_EVENTS_PAIR}" \
    --output "${RUNS_DIR}/out_analytic_pair" >/dev/null 2>&1

  echo "  - analytic_pair_production threshold/energy + photonuclear giant-dipole sweep (1.0/1.5/2/5/15/23/30 MeV, fast)"
  for PAIR_KEV in 1000 1500 2000 5000 15000 23000 30000; do
    PAIR_MEV="$(awk -v k="${PAIR_KEV}" 'BEGIN { printf "%.3f", k / 1000.0 }')"
    rm -rf "${RUNS_DIR}/out_analytic_pair_e${PAIR_KEV}keV"
    trech_run examples/scenarios/analytic_pair_production/analytic_pair_production.js \
      --events "${N_EVENTS_PAIR}" --param "energy_mev=${PAIR_MEV}" \
      --output "${RUNS_DIR}/out_analytic_pair_e${PAIR_KEV}keV" >/dev/null 2>&1
  done

  echo "  - analytic_pair_production photonuclear model comparison (Bertini below 200 MeV, 15/23/30 MeV, fast)"
  for PAIR_KEV in 15000 23000 30000; do
    PAIR_MEV="$(awk -v k="${PAIR_KEV}" 'BEGIN { printf "%.3f", k / 1000.0 }')"
    rm -rf "${RUNS_DIR}/out_analytic_pair_bertini_e${PAIR_KEV}keV"
    trech_run examples/scenarios/analytic_pair_production/analytic_pair_production.js \
      --events "${N_EVENTS_PAIR}" --param "energy_mev=${PAIR_MEV}" --param "gamma_nuclear_le_limit_mev=0" \
      --output "${RUNS_DIR}/out_analytic_pair_bertini_e${PAIR_KEV}keV" >/dev/null 2>&1
  done

  if [[ "${SKIP_GOW}" != "1" ]]; then
    echo "  - validation_glass_of_water"
    rm -rf "${RUNS_DIR}/out_validation_gow"
    trech_run examples/scenarios/validation_glass_of_water/validation_glass_of_water.js \
      --events "${N_EVENTS_GOW}" \
      --output "${RUNS_DIR}/out_validation_gow" >/dev/null 2>&1

    echo "  - glass_of_water_varied (anti-degeneration sampling-diversity guard)"
    rm -rf "${RUNS_DIR}/out_gow_varied"
    trech_run examples/scenarios/glass_of_water_varied/glass_of_water_varied.js \
      --events "${N_EVENTS_VARIED}" \
      --output "${RUNS_DIR}/out_gow_varied" >/dev/null 2>&1
  fi

  echo "  - surrogate_generic_demo (generic models[]/ctx.predict guard)"
  rm -rf "${RUNS_DIR}/out_surrogate_generic"
  trech_run examples/scenarios/surrogate_generic_demo/surrogate_generic_demo.js \
    --output "${RUNS_DIR}/out_surrogate_generic" >/dev/null 2>&1

  echo "  - surrogate_generic_demo (ethanol material control)"
  rm -rf "${RUNS_DIR}/out_surrogate_generic_ethanol"
  trech_run examples/scenarios/surrogate_generic_demo/surrogate_generic_demo.js \
    --param 'material="G4_ETHYL_ALCOHOL"' \
    --output "${RUNS_DIR}/out_surrogate_generic_ethanol" >/dev/null 2>&1

  if [[ "${SKIP_H2O}" != "1" ]]; then
    echo "  - h2o_fluid (brine + salt; element-component regression guard)"
    rm -rf "${RUNS_DIR}/out_h2o_fluid"
    trech_run examples/scenarios/h2o_fluid/h2o_fluid.js \
      --events "${N_EVENTS_H2O}" \
      --output "${RUNS_DIR}/out_h2o_fluid" >/dev/null 2>&1
  fi

  if [[ "${SKIP_FLUID}" != "1" ]]; then
    echo "  - testscenario_pascal (Pascal's principle, hook-driven bath)"
    rm -rf "${RUNS_DIR}/out_pascal"
    trech_run examples/scenarios/testscenario_pascal/testscenario_pascal.js \
      --events "${N_EVENTS_PASCAL}" \
      --output "${RUNS_DIR}/out_pascal" >/dev/null 2>&1

    echo "  - gas_compression_heat (quantum levels take up compression work; CO2, N2, Ar, H2 at 77 K; ~2 min)"
    rm -rf "${RUNS_DIR}/out_gas_compression_heat" "${RUNS_DIR}/out_gas_compression_heat_nitrogen" \
      "${RUNS_DIR}/out_gas_compression_heat_argon" "${RUNS_DIR}/out_gas_compression_heat_hydrogen_77k"
    trech_run examples/scenarios/gas_compression_heat/gas_compression_heat.js \
      --output "${RUNS_DIR}/out_gas_compression_heat" >/dev/null 2>&1
    trech_run examples/scenarios/gas_compression_heat/gas_compression_heat.js \
      --param 'gas="nitrogen"' --output "${RUNS_DIR}/out_gas_compression_heat_nitrogen" >/dev/null 2>&1
    trech_run examples/scenarios/gas_compression_heat/gas_compression_heat.js \
      --param 'gas="argon"' --output "${RUNS_DIR}/out_gas_compression_heat_argon" >/dev/null 2>&1
    trech_run examples/scenarios/gas_compression_heat/gas_compression_heat.js \
      --param 'gas="hydrogen"' --param initial_temperature_k=77 --param fill_amount_mol=0.0622 \
      --output "${RUNS_DIR}/out_gas_compression_heat_hydrogen_77k" >/dev/null 2>&1

    echo "  - glass_tumbler_flame (glass of water on a flame; tempered and annealed soda-lime and borosilicate; side by side, ~90 s)"
    TUMBLER_PIDS=()
    for tumbler in "" annealed borosilicate borosilicate_annealed; do
      tumbler_args=()
      [[ "${tumbler}" == *borosilicate* ]] && tumbler_args+=(--param 'glass="borosilicate"')
      [[ "${tumbler}" == *annealed* ]] && tumbler_args+=(--param 'cooling="annealed"')
      tumbler_out="${RUNS_DIR}/out_glass_tumbler_flame${tumbler:+_${tumbler}}"
      rm -rf "${tumbler_out}"
      (TRECH_RUN_LOG="${TRECH_RUN_LOG}.tumbler${tumbler:+_${tumbler}}"
       trech_run examples/scenarios/glass_tumbler_flame/glass_tumbler_flame.js \
         ${tumbler_args[@]+"${tumbler_args[@]}"} --output "${tumbler_out}" >/dev/null 2>&1) &
      TUMBLER_PIDS+=($!)
    done
    for tumbler_pid in "${TUMBLER_PIDS[@]}"; do wait "${tumbler_pid}"; done

    echo "  - glass_vessel_burst (sealed glass vessel with water in an oven; annealed, tempered, cooler oven, thicker wall; side by side, ~80 s)"
    VESSEL_PIDS=()
    for vessel in "" tempered cooler_oven thicker_wall; do
      vessel_args=()
      case "${vessel}" in
        tempered) vessel_args=(--param 'cooling="tempered"') ;;
        cooler_oven) vessel_args=(--param oven_temperature_k=470) ;;
        thicker_wall) vessel_args=(--param wall_mm=3) ;;
      esac
      vessel_out="${RUNS_DIR}/out_glass_vessel_burst${vessel:+_${vessel}}"
      rm -rf "${vessel_out}"
      (TRECH_RUN_LOG="${TRECH_RUN_LOG}.vessel${vessel:+_${vessel}}"
       trech_run examples/scenarios/glass_vessel_burst/glass_vessel_burst.js \
         ${vessel_args[@]+"${vessel_args[@]}"} --output "${vessel_out}" >/dev/null 2>&1) &
      VESSEL_PIDS+=($!)
    done
    for vessel_pid in "${VESSEL_PIDS[@]}"; do wait "${vessel_pid}"; done

    echo "  - testscenario_osmotic (osmosis across a semipermeable membrane)"
    rm -rf "${RUNS_DIR}/out_osmotic"
    trech_run examples/scenarios/testscenario_osmotic/testscenario_osmotic.js \
      --events "${N_EVENTS_OSMOTIC}" \
      --output "${RUNS_DIR}/out_osmotic" >/dev/null 2>&1
    # The membrane operator (the default) beside a shadow teacher membrane that only observes
    # (osmotic_membrane_operator_tracks_teacher; about 60 s).
    rm -rf "${RUNS_DIR}/out_osmotic_membrane_operator"
    trech_run examples/scenarios/testscenario_osmotic/testscenario_osmotic.js \
      --events "${N_EVENTS_OSMOTIC}" --param membrane_source='"operator"' \
      --param shadow_membrane_teacher=true \
      --output "${RUNS_DIR}/out_osmotic_membrane_operator" >/dev/null 2>&1
    rm -rf "${RUNS_DIR}/out_osmotic_reference"
    trech_run examples/scenarios/testscenario_osmotic/testscenario_osmotic.js \
      --events "${N_EVENTS_OSMOTIC}" --param physics_source='"reference"' \
      --output "${RUNS_DIR}/out_osmotic_reference" >/dev/null 2>&1

    echo "  - testscenario_efflux (passive membrane efflux vs first-order law)"
    echo "    PubChem inputs (${PUBCHEM_MODE}) -> ${PUBCHEM_CACHE}"
    prepare_pubchem benzene "D-glucose" >/dev/null
    rm -rf "${RUNS_DIR}/out_efflux"
    TRECH_PUBCHEM_CACHE_DIR="${PUBCHEM_CACHE}" trech_run examples/scenarios/testscenario_efflux/testscenario_efflux.js \
      --events "${N_EVENTS_EFFLUX}" \
      --output "${RUNS_DIR}/out_efflux" >/dev/null 2>&1
    rm -rf "${RUNS_DIR}/out_efflux_reference"
    TRECH_PUBCHEM_CACHE_DIR="${PUBCHEM_CACHE}" trech_run examples/scenarios/testscenario_efflux/testscenario_efflux.js \
      --events "${N_EVENTS_EFFLUX}" --param physics_source='"reference"' \
      --output "${RUNS_DIR}/out_efflux_reference" >/dev/null 2>&1
    echo "  - testscenario_efflux driven by the frozen learned-domain transport law (closed loop)"
    rm -rf "${RUNS_DIR}/out_efflux_learned_deploy"
    TRECH_PUBCHEM_CACHE_DIR="${PUBCHEM_CACHE}" trech_run examples/scenarios/testscenario_efflux/testscenario_efflux.js \
      --events "${N_EVENTS_EFFLUX}" --param learn_domains='"deploy"' \
      --param domain_learner_model='"data/efflux_domain_learner/transport.json"' \
      --output "${RUNS_DIR}/out_efflux_learned_deploy" >/dev/null 2>&1

    echo "  - beaker_water_n_pentane (Geant4+structure cascade -> layers, colour, evaporation)"
    echo "    PubChem structures (${PUBCHEM_MODE}) -> ${PUBCHEM_CACHE}"
    prepare_pubchem water n-pentane >/dev/null
    rm -rf "${RUNS_DIR}/out_beaker_water_n_pentane"
    TRECH_PUBCHEM_CACHE_DIR="${PUBCHEM_CACHE}" trech_run \
      examples/scenarios/beaker_water_n_pentane/beaker_water_n_pentane.js \
      --output "${RUNS_DIR}/out_beaker_water_n_pentane" >/dev/null 2>&1

    echo "  - glass_from_sand (a material CREATED during the run: per-material operators)"
    rm -rf "${RUNS_DIR}/out_glass_from_sand"
    # Declared grouping is the reference the default (domain) grouping is graded against.
    trech_run examples/scenarios/glass_from_sand/glass_from_sand.js \
      --param grouping='"declared"' \
      --output "${RUNS_DIR}/out_glass_from_sand" >/dev/null 2>&1
    rm -rf "${RUNS_DIR}/out_glass_from_sand_reference"
    trech_run examples/scenarios/glass_from_sand/glass_from_sand.js \
      --param physics_source='"reference"' --param grouping='"declared"' \
      --output "${RUNS_DIR}/out_glass_from_sand_reference" >/dev/null 2>&1
    rm -rf "${RUNS_DIR}/out_glass_from_sand_set_conduction"
    trech_run examples/scenarios/glass_from_sand/glass_from_sand.js \
      --param conduction_source='"set_network"' --param grouping='"declared"' \
      --output "${RUNS_DIR}/out_glass_from_sand_set_conduction" >/dev/null 2>&1
    rm -rf "${RUNS_DIR}/out_glass_from_sand_conservative_set"
    trech_run examples/scenarios/glass_from_sand/glass_from_sand.js \
      --param conduction_source='"conservative_set"' --param grouping='"declared"' \
      --output "${RUNS_DIR}/out_glass_from_sand_conservative_set" >/dev/null 2>&1
    # Message-passing conduction against conduction resolved in many small steps, at two step lengths.
    CONDUCTION_PIDS=()
    conduction_run() {  # name, sub-steps per tick, then extra parameters
      local out="${RUNS_DIR}/out_glass_from_sand_conduction_$1" sub="$2"; shift 2
      rm -rf "${out}"
      (trech_run examples/scenarios/glass_from_sand/glass_from_sand.js \
        --param grouping='"declared"' --param engine_field_evolution=false \
        --param emit_training_rows=true --param sub_steps_per_tick="${sub}" \
        "$@" --output "${out}" >/dev/null 2>&1) &
      CONDUCTION_PIDS+=("$!")
    }
    conduction_run 15s_resolved 4 --param conduction_inner_steps=64
    conduction_run 15s_one_step 4
    conduction_run 15s_passes 4 --param conduction_source='"message_passing"'
    conduction_run 60s_resolved 1 --param conduction_inner_steps=256
    conduction_run 60s_one_step 1
    conduction_run 60s_passes 1 --param conduction_source='"message_passing"'
    for conduction_pid in "${CONDUCTION_PIDS[@]}"; do wait "${conduction_pid}"; done
    # Domain routing on lattice sizes its ranges were not measured on, beside declared materials.
    LATTICE_PIDS=()
    for cells in 5 10; do
      for grouping in declared domain; do
        lattice_out="${RUNS_DIR}/out_glass_from_sand_lattice_${cells}_${grouping}"
        rm -rf "${lattice_out}"
        (trech_run examples/scenarios/glass_from_sand/glass_from_sand.js \
          --param cells_per_side="${cells}" --param grouping="\"${grouping}\"" \
          --param engine_field_evolution=false \
          --output "${lattice_out}" >/dev/null 2>&1) &
        LATTICE_PIDS+=("$!")
      done
    done
    for lattice_pid in "${LATTICE_PIDS[@]}"; do wait "${lattice_pid}"; done
    rm -rf "${RUNS_DIR}/out_glass_from_sand_domain"
    trech_run examples/scenarios/glass_from_sand/glass_from_sand.js \
      --param grouping='"domain"' \
      --output "${RUNS_DIR}/out_glass_from_sand_domain" >/dev/null 2>&1

    echo "  - glass_from_sand at 1820 K (post-thermal material classification)"
    rm -rf "${RUNS_DIR}/out_glass_from_sand_hot"
    trech_run examples/scenarios/glass_from_sand/glass_from_sand.js \
      --param furnace_temperature_k=1820 --param grouping='"declared"' \
      --output "${RUNS_DIR}/out_glass_from_sand_hot" >/dev/null 2>&1
    rm -rf "${RUNS_DIR}/out_glass_from_sand_hot_domain"
    trech_run examples/scenarios/glass_from_sand/glass_from_sand.js \
      --param furnace_temperature_k=1820 --param grouping='"domain"' \
      --output "${RUNS_DIR}/out_glass_from_sand_hot_domain" >/dev/null 2>&1

    echo "  - glass_from_sand online response-domain learning (unlabelled, diagnostic)"
    rm -rf "${RUNS_DIR}/out_glass_from_sand_learn_domains"
    trech_run examples/scenarios/glass_from_sand/glass_from_sand.js \
      --param learn_domains='"learn"' --param grouping='"declared"' \
      --output "${RUNS_DIR}/out_glass_from_sand_learn_domains" >/dev/null 2>&1
    echo "  - glass_from_sand at 1820 K driven by the frozen learned-domain thermal law"
    rm -rf "${RUNS_DIR}/out_glass_from_sand_hot_learned_deploy"
    trech_run examples/scenarios/glass_from_sand/glass_from_sand.js \
      --param furnace_temperature_k=1820 --param learn_domains='"deploy"' \
      --param domain_learner_model='"data/glass_furnace_domain_learner/thermal.json"' \
      --output "${RUNS_DIR}/out_glass_from_sand_hot_learned_deploy" >/dev/null 2>&1
    echo "  - glass_from_sand at 1820 K, chemistry draws driven by the frozen learned-domain odds"
    rm -rf "${RUNS_DIR}/out_glass_from_sand_hot_chemistry_deploy"
    trech_run examples/scenarios/glass_from_sand/glass_from_sand.js \
      --param furnace_temperature_k=1820 --param grouping='"declared"' --param learn_domains='"deploy"' \
      --param chemistry_learner_model='"data/glass_furnace_domain_learner/chemistry.json"' \
      --output "${RUNS_DIR}/out_glass_from_sand_hot_chemistry_deploy" >/dev/null 2>&1
    echo "  - glass_from_sand at 1820 K, negative controls: the chemistry learner's odds scaled by 0.9 and 1.1"
    for factor in 0.9 1.1; do
      control="${RUNS_DIR}/out_glass_from_sand_hot_chemistry_control_x${factor}"
      rm -rf "${control}"
      mkdir -p "${control}"
      PYTHONPATH="${ROOT}/tools/torch" "${PY}" -m trech_torch.domain_learner scale \
        --state "${ROOT}/data/glass_furnace_domain_learner/chemistry.json" \
        --out "${control}/scaled_learner.json" --factor "${factor}" >/dev/null
      trech_run examples/scenarios/glass_from_sand/glass_from_sand.js \
        --param furnace_temperature_k=1820 --param grouping='"declared"' --param learn_domains='"deploy"' \
        --param chemistry_learner_model="\"${control}/scaled_learner.json\"" \
        --output "${control}" >/dev/null 2>&1
    done
    echo "  - glass_from_sand at 1820 K, fit-error control: a chemistry learner taught by the reference maps"
    rm -rf "${RUNS_DIR}/out_glass_from_sand_hot_chemistry_wrong_teacher"
    trech_run examples/scenarios/glass_from_sand/glass_from_sand.js \
      --param furnace_temperature_k=1820 --param grouping='"declared"' --param learn_domains='"deploy"' \
      --param chemistry_learner_model='"data/glass_furnace_domain_learner/chemistry_wrong_teacher.json"' \
      --output "${RUNS_DIR}/out_glass_from_sand_hot_chemistry_wrong_teacher" >/dev/null 2>&1

    echo "  - glass_from_sand high precision (invariant stoichiometric charge)"
    rm -rf "${RUNS_DIR}/out_glass_from_sand_precision_high"
    trech_run examples/scenarios/glass_from_sand/glass_from_sand.js \
      --param precision_profile='"high"' \
      --output "${RUNS_DIR}/out_glass_from_sand_precision_high" >/dev/null 2>&1

    echo "  - lava_lamp (persistent Geant4-seeded inferred thermofluid state)"
    rm -rf "${RUNS_DIR}/out_lava_lamp"
    trech_run examples/scenarios/lava_lamp/lava_lamp.js \
      --output "${RUNS_DIR}/out_lava_lamp" >/dev/null 2>&1

    echo "  - lava_lamp 60-second horizon identity (same 5 s output cadence as default)"
    rm -rf "${RUNS_DIR}/out_lava_lamp_horizon_60s"
    trech_run examples/scenarios/lava_lamp/lava_lamp.js \
      --param duration_s=60 --param simulation_ticks=12 \
      --output "${RUNS_DIR}/out_lava_lamp_horizon_60s" >/dev/null 2>&1

    echo "  - lava_lamp precision refinement via the shared profile (high: 480 parcels, 0.2 s step)"
    # Drives the SAME refinement through the physics-agnostic precision profile
    # instead of hand-set knobs; the output cadence stays pinned to the 60 s
    # comparison run, which is why the reported profile is `custom`.
    rm -rf "${RUNS_DIR}/out_lava_lamp_precision_high"
    trech_run examples/scenarios/lava_lamp/lava_lamp.js \
      --param duration_s=60 --param simulation_ticks=12 \
      --param precision_profile='"high"' \
      --output "${RUNS_DIR}/out_lava_lamp_precision_high" >/dev/null 2>&1

    echo "  - lava_lamp 60-second low-heater control (same material/state, different condition)"
    rm -rf "${RUNS_DIR}/out_lava_lamp_cool_heater"
    trech_run examples/scenarios/lava_lamp/lava_lamp.js \
      --param duration_s=60 --param simulation_ticks=12 \
      --param heater_temperature_k=310 \
      --output "${RUNS_DIR}/out_lava_lamp_cool_heater" >/dev/null 2>&1

    echo "  - lava_lamp README full horizon (100 Geant4 ticks -> 101 persistent ten-minute states)"
    rm -rf "${RUNS_DIR}/out_lava_lamp_readme_10m"
    trech_run examples/scenarios/lava_lamp/lava_lamp.js \
      --param duration_s=600 --param playback_duration_s=10 \
      --param simulation_ticks=100 \
      --output "${RUNS_DIR}/out_lava_lamp_readme_10m" >/dev/null 2>&1

    echo "  - lava_lamp at a held-out 340 K heater: authored, then driven by the frozen learned-domain parcel law"
    rm -rf "${RUNS_DIR}/out_lava_lamp_heater_340"
    trech_run examples/scenarios/lava_lamp/lava_lamp.js \
      --param heater_temperature_k=340 \
      --output "${RUNS_DIR}/out_lava_lamp_heater_340" >/dev/null 2>&1
    rm -rf "${RUNS_DIR}/out_lava_lamp_learned_deploy_340"
    trech_run examples/scenarios/lava_lamp/lava_lamp.js \
      --param heater_temperature_k=340 --param learn_domains='"deploy"' \
      --param domain_learner_model='"data/lava_lamp_domain_learner/parcels.json"' \
      --output "${RUNS_DIR}/out_lava_lamp_learned_deploy_340" >/dev/null 2>&1

    echo "  - testscenario_h2o_electrolysis_combustion (PubChem+Geant4 reaction cycle)"
    echo "    PubChem inputs (${PUBCHEM_MODE}) -> ${PUBCHEM_CACHE}"
    prepare_pubchem water hydrogen oxygen >/dev/null
    rm -rf "${RUNS_DIR}/out_h2o_cycle"
    TRECH_PUBCHEM_CACHE_DIR="${PUBCHEM_CACHE}" trech_run examples/scenarios/testscenario_h2o_electrolysis_combustion/testscenario_h2o_electrolysis_combustion.js \
      --events "${N_EVENTS_H2O_CYCLE}" \
      --output "${RUNS_DIR}/out_h2o_cycle" >/dev/null 2>&1
    rm -rf "${RUNS_DIR}/out_h2o_cycle_reference"
    TRECH_PUBCHEM_CACHE_DIR="${PUBCHEM_CACHE}" trech_run examples/scenarios/testscenario_h2o_electrolysis_combustion/testscenario_h2o_electrolysis_combustion.js \
      --events "${N_EVENTS_H2O_CYCLE}" --param reaction_source='"reference"' \
      --output "${RUNS_DIR}/out_h2o_cycle_reference" >/dev/null 2>&1

    echo "  - briggs_rauscher_oscillator (Geant4+recipe cascade -> emergent oscillating reaction)"
    rm -rf "${RUNS_DIR}/out_briggs_rauscher"
    trech_run examples/scenarios/briggs_rauscher_oscillator/briggs_rauscher_oscillator.js \
      --output "${RUNS_DIR}/out_briggs_rauscher" >/dev/null 2>&1

    echo "  - polyurethane_foam (Geant4+recipe cascade -> emergent expanding, curing rigid foam)"
    echo "    PubChem structures (${PUBCHEM_MODE}) -> ${PUBCHEM_CACHE}"
    prepare_pubchem glycerol "toluene 2,4-diisocyanate" water >/dev/null
    rm -rf "${RUNS_DIR}/out_polyurethane_foam" \
      "${RUNS_DIR}/out_polyurethane_foam_reference" \
      "${RUNS_DIR}/out_polyurethane_foam_zero_g" \
      "${RUNS_DIR}/out_polyurethane_foam_operator"
    TRECH_PUBCHEM_CACHE_DIR="${PUBCHEM_CACHE}" trech_run examples/scenarios/polyurethane_foam/polyurethane_foam.js \
      --output "${RUNS_DIR}/out_polyurethane_foam" >/dev/null 2>&1
    echo "    + retained reference-teacher comparison (same recipe/seed/precision)"
    TRECH_PUBCHEM_CACHE_DIR="${PUBCHEM_CACHE}" trech_run examples/scenarios/polyurethane_foam/polyurethane_foam.js \
      --param 'chemistry_source="reference"' \
      --output "${RUNS_DIR}/out_polyurethane_foam_reference" >/dev/null 2>&1
    echo "    + zero-gravity control (must remove falls and reduce detachment/sag/cracking)"
    TRECH_PUBCHEM_CACHE_DIR="${PUBCHEM_CACHE}" trech_run examples/scenarios/polyurethane_foam/polyurethane_foam.js \
      --param gravity_scale=0 \
      --output "${RUNS_DIR}/out_polyurethane_foam_zero_g" >/dev/null 2>&1

    echo "  - elephants_toothpaste (Geant4+recipe cascade -> emergent catalytic foam eruption)"
    prepare_pubchem "hydrogen peroxide" "potassium iodide" water >/dev/null
    rm -rf "${RUNS_DIR}/out_elephants_toothpaste"
    TRECH_PUBCHEM_CACHE_DIR="${PUBCHEM_CACHE}" trech_run examples/scenarios/elephants_toothpaste/elephants_toothpaste.js \
      --output "${RUNS_DIR}/out_elephants_toothpaste" >/dev/null 2>&1

    echo "  - h2o_molecule_stability (Sputnik: single-molecule bond stability)"
    rm -rf "${RUNS_DIR}/out_h2o_molecule"
    trech_run examples/scenarios/h2o_molecule_stability/h2o_molecule_stability.js \
      --events "${N_EVENTS_MOLECULE}" \
      --output "${RUNS_DIR}/out_h2o_molecule" >/dev/null 2>&1

    echo "  - h2o_cluster_fluid (Sputnik: multi-molecule fluid behavior)"
    rm -rf "${RUNS_DIR}/out_h2o_cluster"
    trech_run examples/scenarios/h2o_cluster_fluid/h2o_cluster_fluid.js \
      --events "${N_EVENTS_CLUSTER}" \
      --output "${RUNS_DIR}/out_h2o_cluster" >/dev/null 2>&1

    if [[ "${SKIP_BULK}" != "1" ]]; then
      # Periodic bulk water with DSF electrostatics + O-O g(r) -- the slowest
      # scenario (~4.3 min at N=108); set SKIP_BULK=1 for a fast suite pass.
      echo "  - h2o_bulk_water (Sputnik: bulk liquid structure, O-O g(r))"
      rm -rf "${RUNS_DIR}/out_h2o_bulk"
      trech_run examples/scenarios/h2o_bulk_water/h2o_bulk_water.js \
        --events "${N_EVENTS_BULK}" \
        --output "${RUNS_DIR}/out_h2o_bulk" >/dev/null 2>&1
    fi

    if [[ "${SKIP_GLASS}" != "1" ]]; then
      # Multi-scale-cascade canonical demo: ~1 L of water poured into a wide glass
      # and shaken, its macro fluid parameters inferred from a nanoscale MD via
      # ctx.cascade, sloshed with a Position-Based-Fluid solver on a spatial grid
      # (~4300 particles, slow ~15-25 min); set SKIP_GLASS=1 for a faster pass.
      echo "  - glass_of_water_shaken (multi-scale cascade: nano -> macro sloshing, poured)"
      rm -rf "${RUNS_DIR}/out_glass_shaken"
      trech_run examples/scenarios/glass_of_water_shaken/glass_of_water_shaken.js \
        --events "${N_EVENTS_GLASS}" \
        --output "${RUNS_DIR}/out_glass_shaken" >/dev/null 2>&1
    fi

    if [[ "${SKIP_DIFFUSION_T}" != "1" ]]; then
      # Rigid-SPC/E self-diffusion swept across 3 temperatures (D(T) trend vs
      # measured water) -- the slowest scenario (~20 min, N=108 over 3 blocks
      # with multi-ps structural equilibration per block); set
      # SKIP_DIFFUSION_T=1 for a faster suite pass.
      echo "  - h2o_diffusion_temperature (Sputnik: self-diffusion D(T) trend)"
      rm -rf "${RUNS_DIR}/out_h2o_diffusion_T"
      trech_run examples/scenarios/h2o_diffusion_temperature/h2o_diffusion_temperature.js \
        --events "${N_EVENTS_DIFFUSION_T}" \
        --output "${RUNS_DIR}/out_h2o_diffusion_T" >/dev/null 2>&1
    fi
  fi

  echo "  - optics_training_panel"
  rm -rf "${RUNS_DIR}/out_optics_panel"
  trech_run examples/scenarios/optics_training_panel/optics_training_panel.js \
    --events 1 \
    --output "${RUNS_DIR}/out_optics_panel" >/dev/null 2>&1

  if [[ "${SKIP_SURROGATE}" != "1" && -d "${RUNS_DIR}/out_optics_panel" ]]; then
    # (a) CI retrain/re-export: refit both index models on the freshly-derived panel and
    # overwrite the committed files, so `git diff data/` flags drift
    # whenever the extractor or dataset changes (same pattern as the report).
    echo "  - re-export refractive-index models -> ${RIDGE_MODEL}, ${REFRACTION_MODEL}"
    "${PY}" "${ROOT}/scripts/validate_optics_surrogate.py" \
      --run "${RUNS_DIR}/out_optics_panel" --no-write \
      --export "${RIDGE_MODEL}" --export-refraction "${REFRACTION_MODEL}" >/dev/null 2>&1

    # (b) end-to-end transport guard: run the opt-in surrogate demo with the
    # just-exported model so the validation case can confirm the learned n was
    # shifted into transport (RINDEX) for NaI.
    echo "  - optics_surrogate_demo (ridge surrogate -> transport)"
    rm -rf "${RUNS_DIR}/out_optics_surrogate"
    trech_run examples/scenarios/optics_surrogate_demo/optics_surrogate_demo.js \
      --events 1 --param "ridge_model=$("${PY}" -c 'import json, sys; print(json.dumps(sys.argv[1]))' "${RIDGE_MODEL}")" \
      --output "${RUNS_DIR}/out_optics_surrogate" >/dev/null 2>&1
  fi
fi

# A refresh-mode suite fetched its PubChem records as it went, so it pins them only now: the
# snapshot holds the records its runs recorded reading, as the cache has them after every run.
# The report then checks each run against it (pubchem_runs), and a run that read bytes a later
# fetch replaced fails the suite. No PubChem-reading run removes a stale snapshot instead.
if [[ "${PUBCHEM_MODE}" == "refresh" ]]; then
  echo "==> Pinning the PubChem inputs the runs read"
  PYTHONPATH="${ROOT}/tools/validation:${PYTHONPATH:-}" "${PY}" -m trech_validation.pubchem_inputs \
    --cache-dir "${PUBCHEM_CACHE}" --from-runs "${RUNS_DIR}" \
    --write-snapshot "${RUNS_DIR}/pubchem_input_snapshot.json"
fi

echo "==> Running validation"
PYTHONPATH="${ROOT}/tools/validation:${PYTHONPATH:-}" "${PY}" -m trech_validation \
  --runs-dir "${RUNS_DIR}" \
  --report "${REPORT_MD}" \
  --json "${REPORT_JSON}"

echo "==> Report: ${REPORT_MD}"
echo "==> Sidecar: ${REPORT_JSON}"

if [[ "${SKIP_GOW}" != "1" && -d "${RUNS_DIR}/out_validation_gow" ]]; then
  echo "==> Running glass-of-water classical-optics validator"
  "${PY}" "${ROOT}/scripts/validate_glass_of_water.py" \
    --run "${RUNS_DIR}/out_validation_gow" \
    --report "${REPORT_GOW_MD}" \
    --json "${REPORT_GOW_JSON}" \
    --txt "${REPORT_GOW_TXT}"
fi

if [[ -d "${RUNS_DIR}/out_optics_panel" ]]; then
  echo "==> Running optics surrogate held-out validator"
  "${PY}" "${ROOT}/scripts/validate_optics_surrogate.py" \
    --run "${RUNS_DIR}/out_optics_panel" \
    --report "${REPORT_OPTICS_MD}" --json "${REPORT_OPTICS_JSON}" --txt "${REPORT_OPTICS_TXT}"
fi

# The scenario purity report reads the committed validation report and every
# bundle's sources; refresh it whenever the default report was rewritten.
if [[ "${REPORT_JSON}" == "docs/validation/validation_report.json" ]]; then
  echo "==> Refreshing docs/validation/TRECH_current_scenarios_purity.md"
  PYTHONPATH="${ROOT}/tools/validation:${PYTHONPATH:-}" "${PY}" -m trech_validation.purity
fi
