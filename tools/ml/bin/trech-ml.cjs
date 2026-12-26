#!/usr/bin/env node
'use strict';
// trech-ml — JS model definitions, structure searches and the checkpoint store.
//
//   trech-ml inspect <file.js> [--stdin]          evaluate definitions/searches (live-edit check)
//   trech-ml list [--sort uses|recent|name|size]   registered models with usage and disk size
//   trech-ml show <name|id>                        every checkpoint of a model / one checkpoint
//   trech-ml resolve <name> [--version N] [--definition file.js]
//   trech-ml train <file.js> [--model name] [--role final|intermediate] [--activate] [--validate] [--dry-run] [--no-budget]
//   trech-ml search <file.js> [--search name] [--validate] [--dry-run] [--no-budget]
//   trech-ml harvest <file.js> [--harvest name] [--jobs N] [--dry-run] [--trech CMD|JSON-array] [--reuse-engine-change]
//                                                  run a defineHarvest grid with `trech run` (resumable), N at once
//   trech-ml infer <file.js> [--inference name] [--dry-run] [--trech CMD|JSON-array]
//                                                  run a defineInference job in the engine; exit 1 if it misses its maxRmse
//   trech-ml budget [--max-bytes 2G] [--unused-days D] [--roles r,...] [--keep-last 3] | budget --clear
//                                                  standing disk budget, enforced after every train/register/search
//   trech-ml validate <id|name> [--definition file.js [--model n]] [--test-run dir]... [--min-r2 R]
//   trech-ml register <model.json> [--name n | --definition file.js --model n] [--pt model.pt] [--role r] [--no-budget]
//   trech-ml touch --run <dir>... | touch <id>...  record usage (from run provenance SHA-256)
//   trech-ml usage                       fold the engine's usage journal (usage.jsonl) into the index
//   trech-ml accept <id|name> [file.inference.js[#job] ...]
//                                                  run the jobs a checkpoint must pass before it can be active (default: its
//                                                  definition's acceptance list); exit 1 if it does not pass
//   trech-ml pin|unpin|activate <id> [--force] ; deactivate <name>
//   trech-ml delete <id> | delete <name> --all [--force] [--yes]
//   trech-ml prune [--name n] [--keep-last 3] [--unused-days D] [--roles candidate,...] [--max-bytes 2G] [--yes]
//   trech-ml verify ; trech-ml gc [--yes]
//
// Global: --store DIR (default $TRECH_MODEL_STORE or <repo>/build/model_store), --root DIR,
// --python CMD|JSON-array (default $TRECH_ML_PYTHON / $TRECH_PYTHON / python3), --json,
// --trech CMD|JSON-array (default $TRECH_BIN, else the newest build/rel or build/dev trech).
// Deletions print their plan and change nothing unless --yes is given.
const path = require('node:path');
const { evaluate, summarize } = require('../lib/load');
const { ModelStore, StoreError, parseBytes } = require('../lib/store');
const { Orchestrator, repoRoot, inferenceLine, INFERENCE_REPORT_FILE } = require('../lib/orchestrate');

const FLAGS_WITH_VALUES = new Set(['store', 'root', 'python', 'sort', 'version', 'definition', 'model', 'role', 'search', 'name',
  'pt', 'keep-last', 'unused-days', 'roles', 'max-bytes', 'run', 'test-run', 'path', 'timeout-ms', 'min-r2', 'harvest', 'inference', 'trech', 'jobs']);

function parse(argv) {
  const out = { _: [], flags: {} };
  for (let i = 0; i < argv.length; ++i) {
    const arg = argv[i];
    if (!arg.startsWith('--')) { out._.push(arg); continue; }
    const [key, inline] = arg.slice(2).split(/=(.*)/s);
    if (FLAGS_WITH_VALUES.has(key)) {
      const value = inline !== undefined ? inline : argv[++i];
      if (value === undefined) throw new StoreError('usage', '--' + key + ' needs a value');
      if (key === 'run' || key === 'test-run') (out.flags[key] = out.flags[key] || []).push(value);
      else out.flags[key] = value;
    } else {
      out.flags[key] = true;
    }
  }
  return out;
}

function storeDir(flags, root) {
  return path.resolve(flags.store || process.env.TRECH_MODEL_STORE || path.join(root, 'build', 'model_store'));
}

function human(bytes) {
  if (bytes === null || bytes === undefined) return '-';
  const units = ['B', 'KiB', 'MiB', 'GiB', 'TiB'];
  let v = bytes, u = 0;
  while (v >= 1024 && u < units.length - 1) { v /= 1024; ++u; }
  return (u ? v.toFixed(1) : String(v)) + ' ' + units[u];
}

function readStdin() {
  return require('node:fs').readFileSync(0, 'utf8');
}

function load(file, flags) {
  if (!file) throw new StoreError('usage', 'a definition file is required');
  const loaded = evaluate(file, { source: flags.stdin ? readStdin() : undefined, timeoutMs: flags['timeout-ms'] ? Number(flags['timeout-ms']) : undefined });
  if (!loaded.ok) throw new StoreError('definition', loaded.errors.map((e) => (e.line ? file + ':' + e.line + ': ' : '') + e.message).join('\n'));
  return loaded;
}

function pick(list, name, kind, file) {
  if (name) {
    const hit = list.find((d) => d.name === name);
    if (!hit) throw new StoreError('usage', file + ' declares no ' + kind + ' named ' + name);
    return [hit];
  }
  if (!list.length) throw new StoreError('usage', file + ' declares no ' + kind);
  return list;
}

function validationLine(v) {
  return v.status.toUpperCase() + '  passed ' + v.passed.length + (v.failed.length ? '  FAILED ' + v.failed.join(',') : '') +
    (v.warned.length ? '  warn ' + v.warned.join(',') : '') + (v.skipped.length ? '  skipped ' + v.skipped.join(',') : '');
}

function sortModels(models, key) {
  const by = {
    uses: (a, b) => b.use_count - a.use_count || (b.last_used_at || '').localeCompare(a.last_used_at || '') || a.name.localeCompare(b.name),
    recent: (a, b) => (b.last_used_at || '').localeCompare(a.last_used_at || '') || a.name.localeCompare(b.name),
    size: (a, b) => b.size_bytes - a.size_bytes || a.name.localeCompare(b.name),
    name: (a, b) => a.name.localeCompare(b.name)
  }[key || 'uses'];
  if (!by) throw new StoreError('usage', '--sort must be uses, recent, name or size');
  return models.slice().sort(by);
}

async function main(argv) {
  const { _: args, flags } = parse(argv);
  const command = args.shift();
  const root = path.resolve(flags.root || repoRoot());
  const json = !!flags.json;
  const print = (value, text) => process.stdout.write(json ? JSON.stringify(value) + '\n' : (typeof text === 'function' ? text(value) : text || JSON.stringify(value, null, 2)) + '\n');
  if (!command || command === 'help' || flags.help) {
    process.stdout.write(require('node:fs').readFileSync(__filename, 'utf8').split('\n').filter((l) => l.startsWith('//')).slice(0, 30).map((l) => l.slice(3)).join('\n') + '\n');
    return 0;
  }
  if (command === 'inspect') {
    const file = args[0] || flags.path;
    if (!file) throw new StoreError('usage', 'inspect needs a file');
    const loaded = evaluate(file, { source: flags.stdin ? readStdin() : undefined, timeoutMs: flags['timeout-ms'] ? Number(flags['timeout-ms']) : undefined });
    const summary = summarize(loaded);
    print(summary, (s) => [s.file + (s.ok ? '  OK' : '  ERRORS'),
      ...s.definitions.map((d) => '  model  ' + d.name + '  ' + d.structure_label + '  ' + d.structure_id + '  params=' + d.parameter_count +
        '  [' + d.inputs.join(',') + '] → [' + d.outputs.join(',') + ']' + (d.scale ? '  @' + d.scale : '')),
      ...s.searches.map((x) => '  search ' + x.name + '  ' + x.strategy + '  candidates=' + x.candidates.length + '  objective=' + x.objective),
      ...(s.harvests || []).map((h) => '  harvest ' + h.name + '  ' + h.scenario + '  runs=' + h.runs.length + '  → ' + h.output),
      ...(s.inferences || []).map((x) => '  infer  ' + x.name + '  ' + x.models.map((m) => m.name + '@' + (m.scale || '?')).join(' → ') + '  ' + x.kind + '=' + x.rows.length + '  → ' + x.output),
      ...s.errors.map((e) => '  ' + (e.warning ? 'warning' : 'error') + (e.line ? ' line ' + e.line : '') + ': ' + e.message)].join('\n'));
    return summary.ok ? 0 : 1;
  }

  const store = new ModelStore(storeDir(flags, root));
  const emit = json ? (event) => process.stdout.write(JSON.stringify(event) + '\n')
    : (event) => process.stderr.write((event.event === 'trainer' || event.event === 'trech' ? '    ' + event.line : event.event === 'candidate'
      ? '  [' + event.index + '/' + event.total + '] ' + event.structure_label + '  loss=' + (event.loss === null ? 'n/a' : event.loss.toPrecision(5)) + (event.error ? '  ERROR ' + event.error.split('\n')[0] : '')
      : '[' + event.event + '] ' + (event.message || event.checkpoint || '')) + '\n');
  // SIGINT/SIGTERM cancel a running train, search, validate, harvest, infer or accept: the trainer or trech
  // child is stopped, staging or the partial run removed, unfinished checkpoints dropped and
  // nothing activated (exit 130).
  const controller = new AbortController();
  if (['train', 'search', 'validate', 'harvest', 'infer', 'accept'].includes(command))
    for (const signal of ['SIGINT', 'SIGTERM']) process.once(signal, () => controller.abort());
  const jobs = flags.jobs === undefined ? 1 : Number(flags.jobs);
  if (!Number.isInteger(jobs) || jobs < 1 || jobs > 256) throw new StoreError('usage', '--jobs must be a whole number from 1 to 256');
  const orchestrator = new Orchestrator(store, { root, python: flags.python, trech: flags.trech, emit, signal: controller.signal,
    reuseAcrossEngine: !!flags['reuse-engine-change'], jobs });

  // The store's standing budget (trech-ml budget) runs after every command that registers
  // checkpoints (train, register, search), never deleting the ones the command just made.
  const enforceBudget = (made) => {
    const budget = flags['no-budget'] ? null : store.applyBudget({ protect: made });
    const line = budget ? '\nbudget: deleted ' + budget.removed.length + ' checkpoint(s), freeing ' + human(budget.bytes_freed) +
      '; store ' + human(budget.total_after) + (budget.fits === false ? ' (still over the size budget: the rest is pinned, active, newest or just registered)' : '') : '';
    const summary = budget && { removed: budget.removed.map((c) => c.id), bytes_freed: budget.bytes_freed, total_after: budget.total_after, fits: budget.fits };
    return { line, summary };
  };

  switch (command) {
    case 'list': {
      if (store.pendingUsage()) store.ingestUsage();
      const summary = store.summary();
      summary.models = sortModels(summary.models, flags.sort);
      if (json) { print(summary); return 0; }
      const rows = summary.models.map((m) => [m.name, String(m.versions), String(m.use_count), m.last_used_at || 'never', human(m.size_bytes),
        m.active || '-', m.pinned ? String(m.pinned) : '-']);
      const head = ['model', 'versions', 'uses', 'last used', 'size', 'active', 'pinned'];
      const widths = head.map((h, i) => Math.max(h.length, ...rows.map((r) => r[i].length)));
      const fmt = (r) => r.map((c, i) => c.padEnd(widths[i])).join('  ');
      print(null, [store.dir + '  (' + human(summary.total_bytes) + ')', fmt(head), ...rows.map(fmt)].join('\n'));
      return 0;
    }
    case 'show': {
      const index = store.read();
      const ref = args[0];
      const entry = index.models[ref];
      const hit = entry ? null : store.find(index, ref);
      if (!entry && !hit) throw new StoreError('missing', 'no model or checkpoint ' + ref);
      const value = entry || hit.checkpoint;
      print(value, (v) => v.checkpoints ? [v.name + '  active=' + (v.active || '-'), ...v.checkpoints.map((c) => '  ' + c.id.padEnd(28) + ' ' +
        c.role.padEnd(12) + c.structure_label.padEnd(30) + c.structure_id + '  uses=' + c.use_count + '  last=' + (c.last_used_at || 'never') +
        '  ' + human(c.size_bytes) + (c.pinned ? '  PINNED' : '') + (c.holdout_source ? '  holdout=' + c.holdout_source : '') + (c.validation ? '  validation=' + c.validation.status : '') +
        (c.acceptance_required || c.acceptance ? '  acceptance=' + (store.acceptanceProblems(c).length ? 'no' : 'pass') : ''))].join('\n') : JSON.stringify(v, null, 2));
      return 0;
    }
    case 'resolve': {
      let definition = null;
      if (flags.definition) definition = pick(load(flags.definition, {}).definitions, flags.model || args[0], 'model', flags.definition)[0];
      const checkpoint = store.ml.resolve(store.read(), args[0], { version: flags.version ? Number(flags.version) : undefined, definition });
      const file = checkpoint.files.find((f) => f.format === 'generic_surrogate');
      const value = Object.assign({}, checkpoint, { absolute_path: path.join(store.dir, file.path) });
      print(value, (v) => v.id + ' (' + v.resolved_by + ')  ' + v.absolute_path);
      return 0;
    }
    case 'train': {
      const file = args[0];
      const loaded = load(file, flags);
      const defs = pick(loaded.definitions, flags.model, 'model definition', file);
      if (flags['dry-run']) {
        print(defs.map((d) => ({ name: d.name, structure_id: d.structure_id, command: orchestrator.plan(d, d.training.testRuns.length ? d.training.testRuns : d.training.validationRuns) })),
          (v) => v.map((p) => p.name + ' ' + p.structure_id + '\n  ' + p.command.join(' ')).join('\n'));
        return 0;
      }
      const records = [];
      for (const d of defs) records.push(await orchestrator.train(d, { role: flags.role || 'final', activate: !!flags.activate, validate: !!flags.validate, sourceFile: path.relative(root, path.resolve(file)) }));
      const budget = enforceBudget(records.map((r) => r.id));
      if (json) emit({ event: 'done', checkpoints: records.map((r) => r.id), validation: records.map((r) => r.validation || null), budget: budget.summary });
      else print(null, records.map((r) => (r.duplicate ? 'unchanged (identical bytes) ' : 'registered ') + r.id + '  ' + r.structure_label + '  ' + r.structure_id +
        (r.validation ? '\n  validation ' + validationLine(r.validation) : '')).join('\n') + budget.line);
      return records.some((r) => r.validation && r.validation.status === 'fail') ? 1 : 0;
    }
    case 'search': {
      const file = args[0];
      const loaded = load(file, flags);
      const searches = pick(loaded.searches, flags.search, 'structure search', file);
      if (flags['dry-run']) {
        const summary = summarize(loaded).searches.filter((s) => searches.some((x) => x.name === s.name));
        print(summary, (v) => v.map((s) => s.name + ' (' + s.strategy + ', objective ' + s.objective + ')\n' + s.candidates.map((c) =>
          '  ' + c.structure_label.padEnd(32) + c.structure_id + '  params=' + c.parameter_count).join('\n') +
          (s.skipped.length ? '\n  skipped: ' + s.skipped.map((k) => k.structure + ' (' + k.reason + ')').join(', ') : '')).join('\n'));
        return 0;
      }
      const reports = [];
      for (const s of searches) reports.push(await orchestrator.search(loaded, s, { sourceFile: path.relative(root, path.resolve(file)), validate: !!flags.validate }));
      const { line: budgetLine, summary: budgetSummary } = enforceBudget(reports.map((r) => r.best && r.best.checkpoint).filter(Boolean));
      if (json) emit({ event: 'done', reports: reports.map((r) => r.report), best: reports.map((r) => r.best && r.best.checkpoint),
        validation: reports.map((r) => r.validation || null), budget: budgetSummary });
      else print(null, reports.map((r) => r.name + ': best ' + (r.best ? r.best.checkpoint + ' ' + r.best.structure_label + ' (selection loss ' +
        r.best.selection_loss + (r.best.selection_loss_stderr !== null && r.best.selection_loss_stderr !== undefined ? ' ± ' + r.best.selection_loss_stderr.toPrecision(3) : '') +
        ', holdout ' + r.best.holdout_source + ')' : 'none') +
        (r.selection ? '\n  selection (' + r.selection.rule + '): ' + r.selection.note : '') +
        (r.validation ? '\n  validation ' + validationLine(r.validation) : '') +
        '\n  report ' + path.join(store.dir, r.report)).join('\n') + budgetLine);
      return reports.some((r) => r.validation && r.validation.status === 'fail') ? 1 : 0;
    }
    case 'harvest': {
      const file = args[0];
      const loaded = load(file, flags);
      const harvests = pick(loaded.harvests || [], flags.harvest, 'harvest', file);
      if (flags['dry-run']) {
        const plans = harvests.map((h) => ({ name: h.name, harvest_hash: h.harvest_hash, output: h.output, runs: orchestrator.harvestPlan(h) }));
        print(plans, (v) => v.map((h) => h.name + ' (' + h.runs.length + ' runs → ' + h.output + ')\n' +
          h.runs.map((r) => '  ' + r.name + '  ' + r.command.join(' ')).join('\n')).join('\n'));
        return 0;
      }
      const manifests = [];
      for (const h of harvests) manifests.push(await orchestrator.harvest(h, { sourceFile: path.relative(root, path.resolve(file)) }));
      if (json) emit({ event: 'done', harvests: manifests.map((m) => ({ name: m.name, ran: m.ran, reused: m.reused, status: m.status })) });
      else print(null, manifests.map((m) => m.name + ': ' + m.ran + ' run(s) ran, ' + m.reused + ' reused → ' +
        path.join(path.relative(root, path.resolve(root, harvests.find((h) => h.name === m.name).output)), 'harvest_manifest.json')).join('\n'));
      return 0;
    }
    case 'infer': {
      const file = args[0];
      const loaded = load(file, flags);
      const jobsToRun = pick(loaded.inferences || [], flags.inference, 'inference', file);
      if (flags['dry-run']) {
        const plans = jobsToRun.map((j) => { const { prepared, args: _, ...plan } = orchestrator.inferencePlan(j); return plan; });
        print(plans, (v) => v.map((p) => p.name + ' (' + p.rows + ' rows → ' + p.output + ')\n' + p.models.map((m) => '  ' + m.scale + '  ' + m.name + '  ' +
          (m.checkpoint ? m.checkpoint + ' (' + m.resolved_by + ')' : m.path) + '  ' + m.sha256.slice(0, 12)).join('\n') + '\n  ' + p.command.join(' ')).join('\n'));
        return 0;
      }
      const reports = [];
      for (const j of jobsToRun) reports.push(await orchestrator.infer(j, { sourceFile: path.relative(root, path.resolve(file)) }));
      if (json) emit({ event: 'done', inferences: reports.map((r) => ({ name: r.name, status: r.status, reused: r.run.reused, summary: r.summary, grades: r.grades })) });
      else print(null, reports.map((r, i) => inferenceLine(r) + '\n  report ' + path.join(path.relative(root, path.resolve(root, jobsToRun[i].output)), INFERENCE_REPORT_FILE)).join('\n'));
      return reports.some((r) => r.status === 'fail') ? 1 : 0;
    }
    case 'validate': {
      const ref = args[0];
      if (!ref) throw new StoreError('usage', 'validate needs a checkpoint id or model name');
      const index = store.read();
      let definition = null;
      if (flags.definition) definition = pick(load(flags.definition, {}).definitions, flags.model || (index.models[ref] ? ref : null), 'model', flags.definition)[0];
      const id = index.models[ref] ? store.ml.resolve(index, ref, { definition }).id : ref;
      const summary = await orchestrator.validate(id, { definition, testRuns: flags['test-run'] || null,
        minR2: flags['min-r2'] !== undefined ? Number(flags['min-r2']) : null });
      print(Object.assign({ checkpoint: id }, summary), (v) => v.checkpoint + ' ' + validationLine(v) + '\n  report ' + path.join(store.dir, v.report));
      return summary.status === 'fail' ? 1 : 0;
    }
    case 'register': {
      const source = args[0];
      if (!source) throw new StoreError('usage', 'register needs a model .json');
      let definition = null;
      if (flags.definition) definition = pick(load(flags.definition, {}).definitions, flags.model, 'model', flags.definition)[0];
      const files = [{ format: 'generic_surrogate', source: path.resolve(source) }];
      if (flags.pt) files.push({ format: 'torchscript', source: path.resolve(flags.pt) });
      const record = store.register({ name: flags.name || (definition && definition.name), definition, files, role: flags.role || 'final',
        holdoutSource: 'carried', sourceFile: flags.definition ? path.relative(root, path.resolve(flags.definition)) : path.relative(root, path.resolve(source)) });
      const budget = enforceBudget([record.id]);
      print(Object.assign({}, record, { budget: budget.summary }), (r) => (r.duplicate ? 'unchanged (identical bytes) ' : 'registered ') + r.id + '  ' + r.structure_label + '  ' + r.structure_id + budget.line);
      return 0;
    }
    case 'usage': {
      const pending = store.pendingUsage();
      const stats = pending ? store.ingestUsage() : { lines: 0, runs: 0, already_recorded: 0, malformed: 0, touched: [] };
      print(stats, (r) => r.lines ? 'engine journal: ' + r.runs + ' run(s) recorded' + (r.already_recorded ? ', ' + r.already_recorded + ' already recorded' : '') +
        (r.malformed ? ', ' + r.malformed + ' malformed line(s) skipped' : '') + (r.touched.length ? '; used ' + r.touched.join(', ') : '; no registered checkpoint matched')
        : 'engine journal: nothing pending');
      return 0;
    }
    case 'touch': {
      const results = [];
      for (const run of flags.run || []) results.push(store.touchRun(path.resolve(run)));
      if (args.length) results.push(store.touch({ ids: args }));
      if (!results.length) throw new StoreError('usage', 'touch needs --run <dir> or checkpoint ids');
      print(results, (v) => v.map((r) => (r.run ? r.run + ': ' : '') + (r.already_recorded ? (r.recorded_by === 'engine' ? 'already recorded by the engine' : 'already recorded') : r.touched.length ? 'used ' + r.touched.join(', ') : 'no registered checkpoint was loaded')).join('\n'));
      return 0;
    }
    case 'pin': case 'unpin': {
      const record = store.setPinned(args[0], command === 'pin');
      print(record, (r) => r.id + (r.pinned ? ' pinned' : ' unpinned'));
      return 0;
    }
    case 'activate': {
      const record = orchestrator.activate(args[0], { force: !!flags.force });
      print(record, (r) => r.name + ' active = ' + r.id);
      return 0;
    }
    case 'accept': {
      const ref = args.shift();
      if (!ref) throw new StoreError('usage', 'accept needs a checkpoint id or model name');
      const index = store.read();
      const id = index.models[ref] ? store.ml.resolve(index, ref, {}).id : ref;
      const results = await orchestrator.accept(id, args);
      print({ event: 'done', checkpoint: id, results }, (v) => v.results.map((r) => v.checkpoint + (r.status === 'pass' ? ' passes ' : ' does not pass ') + r.ref +
        r.jobs.map((j) => '\n  ' + j.name + ' ' + j.status + (j.failed.length ? ' (' + j.failed.join(', ') + ')' : '') + '  report ' + j.report).join('')).join('\n'));
      return results.some((r) => r.status !== 'pass') ? 1 : 0;
    }
    case 'deactivate': {
      print(store.deactivate(args[0]), (r) => r.name + ' has no active checkpoint (newest final/best resolves)');
      return 0;
    }
    case 'delete': {
      const options = { all: !!flags.all, force: !!flags.force };
      const plan = store.deletePlan(args[0], options);
      if (!flags.yes) {
        print(Object.assign({ dry_run: true }, plan), (p) => ['would delete ' + p.delete.length + ' checkpoint(s), ' + human(p.bytes) + ':',
          ...p.delete.map((d) => '  ' + d.id), ...p.blocked.map((b) => '  kept ' + b.id + ' (' + b.reason + '; --force to delete)'), 're-run with --yes to delete'].join('\n'));
        return plan.delete.length ? 2 : 0;
      }
      const result = store.remove(args[0], options);
      print(result, (r) => 'deleted ' + r.removed.map((x) => x.id).join(', ') + ' (' + human(r.bytes_freed) + ' freed)' +
        (r.blocked.length ? '; kept ' + r.blocked.map((b) => b.id + ' (' + b.reason + ')').join(', ') : ''));
      return 0;
    }
    case 'budget': {
      const given = ['max-bytes', 'unused-days', 'roles', 'keep-last'].some((k) => flags[k] !== undefined);
      let result;
      if (flags.clear) result = store.setBudget(null);
      else if (given) result = store.setBudget({
        maxBytes: parseBytes(flags['max-bytes']),
        unusedDays: flags['unused-days'] !== undefined ? Number(flags['unused-days']) : null,
        roles: flags.roles ? String(flags.roles).split(',').map((r) => r.trim()).filter(Boolean) : null,
        keepLast: flags['keep-last'] !== undefined ? Number(flags['keep-last']) : 3 });
      else result = store.budget();
      print({ budget: result }, (r) => r.budget ? 'budget: ' + [r.budget.max_bytes !== null ? 'at most ' + human(r.budget.max_bytes) : null,
        r.budget.unused_days !== null ? 'unused for ' + r.budget.unused_days + ' day(s) deleted' : null,
        r.budget.roles ? 'roles ' + r.budget.roles.join(',') : null, 'keep last ' + r.budget.keep_last].filter(Boolean).join('; ') +
        ' (enforced after every train, register and search)' : 'no budget set');
      return 0;
    }
    case 'prune': {
      const policy = {
        name: flags.name || null,
        keepLast: flags['keep-last'] !== undefined ? Number(flags['keep-last']) : 3,
        unusedDays: flags['unused-days'] !== undefined ? Number(flags['unused-days']) : null,
        roles: flags.roles ? String(flags.roles).split(',').map((r) => r.trim()).filter(Boolean) : null,
        maxBytes: parseBytes(flags['max-bytes'])
      };
      if (!Number.isInteger(policy.keepLast) || policy.keepLast < 0) throw new StoreError('usage', '--keep-last must be a non-negative integer');
      if (policy.unusedDays !== null && !(policy.unusedDays >= 0)) throw new StoreError('usage', '--unused-days must be >= 0');
      const result = flags.yes ? store.prune(policy) : Object.assign({ dry_run: true }, store.prunePlan(policy));
      print(result, (r) => [(r.dry_run ? 'would delete ' : 'deleted ') + r.delete.length + ' checkpoint(s), freeing ' + human(r.bytes_freed) +
        ' of ' + human(r.total_bytes), ...r.delete.map((d) => '  ' + d.id.padEnd(28) + d.role.padEnd(12) + 'uses=' + d.use_count + '  idle ' + d.idle_days + ' d  ' + human(d.size_bytes)),
      r.dry_run ? 're-run with --yes to delete' : ''].join('\n'));
      return 0;
    }
    case 'verify': {
      const result = store.verify();
      print(result, (r) => r.files.map((f) => f.status.padEnd(9) + f.id + '  ' + f.path).join('\n') + '\n' + (r.ok ? 'all checkpoints intact' : 'PROBLEMS FOUND'));
      return result.ok ? 0 : 1;
    }
    case 'gc': {
      const result = flags.yes ? store.gc() : Object.assign({ dry_run: true }, store.gcPlan());
      print(result, (r) => (r.dry_run ? 'would remove ' : 'removed ') + r.orphans.length + ' orphan dir(s), ' + human(r.bytes) +
        r.orphans.map((o) => '\n  ' + o.path).join(''));
      return 0;
    }
    default:
      throw new StoreError('usage', 'unknown command ' + command + ' (run trech-ml help)');
  }
}

main(process.argv.slice(2)).then((code) => { process.exitCode = code; }, (error) => {
  if (error && error.code === 'cancelled') {
    const payload = { event: 'cancelled', message: String(error.message || error) };
    if (process.argv.includes('--json')) process.stdout.write(JSON.stringify(payload) + '\n');
    process.stderr.write('trech-ml: ' + payload.message + '\n');
    process.exitCode = 130;
    return;
  }
  const payload = { event: 'error', code: error.code || 'error', message: String(error.message || error) };
  if (process.argv.includes('--json')) process.stdout.write(JSON.stringify(payload) + '\n');
  process.stderr.write('trech-ml: ' + payload.message + '\n');
  process.exitCode = error.code === 'usage' ? 64 : 1;
});
