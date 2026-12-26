"""Build the glass_from_sand message-passing conduction operator (a conservative finite-step MPNN).

One explicit conduction step moves heat between a cell and its six face neighbours only. Over a
finite step the heat that crosses a face also depends on the neighbours of the two cells it joins,
so no message that reads only its own pair can be right. This builder trains a message-passing
operator that `ctx.interact` runs in passes:

    pass 1   p_i = sum_j k1(x_i, x_j, dt) (T_j - T_i),   h_i = sum_j e(x_i, x_j, dt)
    pass 2   q_i = sum_j [k2 (T_j - T_i) + k2' (p_j - p_i)]
    ...
    last     rate on i from j = c0 (T_j - T_i) + c1 (p_j - p_i) + c2 (q_j - q_i)

Every k and c is a small network of the two cells' melt and converted-silica fractions, the step
length and (after pass 1) the learned neighbourhood summaries h. No material label is read. All
networks are symmetric under swapping the two cells and multiply temperature DIFFERENCES (a basis
output head), so the last message is equal and opposite: the engine keeps the total heat to
rounding, a uniform temperature stays uniform, and the response is exactly linear in temperature.

Teacher: the scenario's own pair conduction resolved with 256 / sub_steps equal steps inside each
sub-step (`conduction_inner_steps`), recorded as whole lattices before and after the step
(`conduction_step_sample`). Each training lattice also carries the temperature pattern on which the
operator is currently most wrong and a random one, whose targets are the same law solved over the
whole step (`exact_change`): furnaces are smooth, and a fit to smooth fields alone gave a step that
amplified rough patterns 1.9 times whenever it was repeated at 60 s. The operator is fitted only
through each cell's temperature change; it never sees a per-pair target or a hidden-state target.

    PYTHONPATH=tools/torch build/render-venv/bin/python tools/torch/build_glass_message_passing_conduction.py

measured:false distillation of an illustrative teacher: it shows an operator that looks past its
own pair driving a scenario, not glass metrology.
"""

from __future__ import annotations

import argparse
import json
import subprocess
import sys
from concurrent.futures import ProcessPoolExecutor, ThreadPoolExecutor
from multiprocessing import get_context
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))

SCENARIO = "examples/scenarios/glass_from_sand/glass_from_sand.js"
RESOLUTION = 256  # equal conduction steps per output tick, whatever the sub-step


def _run(name, seed, furnace, sub, **params):
    return (name, seed, {"furnace_temperature_k": float(furnace), "sub_steps_per_tick": sub,
                         "conduction_inner_steps": -(-RESOLUTION // sub), **params})


# (name, seed, params). Every operating point differs in furnace, ambient or lattice as well as in
# the step (sub_steps_per_tick 1, 2, 3, 4, 6 = 60, 30, 20, 15, 10 s). The scenario's default
# condition (1750 K) appears in no split.
RUNS = {
    "train": [
        _run("train_1500_s4", 20261201, 1500, 4),
        _run("train_1600_s2", 20261202, 1600, 2),
        _run("train_1700_s1", 20261203, 1700, 1),
        _run("train_1880_a350_s2", 20261204, 1880, 2, ambient_temperature_k=350.0),
        _run("train_1650_c5_s1", 20261205, 1650, 1, cells_per_side=5),
        _run("train_1800_s6", 20261206, 1800, 6),
        _run("train_1550_c7_s3", 20261207, 1550, 3, cells_per_side=7),
        _run("train_1860_s1", 20261208, 1860, 1),
        # The next four were the first test runs. Looking at their errors showed that the 7-cell
        # lattice, whose cells end at 5/6 or 6/7 converted silica on either side of the teacher's
        # material switch, was in only one training run. They became training runs and the test
        # runs below were made afterwards.
        _run("test_1530_s1", 20261231, 1530, 1),
        _run("test_1720_c7_s2", 20261232, 1720, 2, cells_per_side=7),
        _run("test_1810_s4", 20261233, 1810, 4),
        _run("test_1640_a360_s3", 20261234, 1640, 3, ambient_temperature_k=360.0),
        _run("train_1765_c7_s1", 20261209, 1765, 1, cells_per_side=7),
    ],
    "validation": [
        _run("valid_1560_c5_s2", 20261211, 1560, 2, cells_per_side=5),
        _run("valid_1820_a400_s1", 20261212, 1820, 1, ambient_temperature_k=400.0),
        _run("valid_1690_s4", 20261213, 1690, 4),
    ],
    # Nine runs: the run-level (grouped) conformal interval needs R >= c/(1-c) = 9 at 90%.
    "calibration": [
        _run("calib_1620_s1", 20261221, 1620, 1),
        _run("calib_1790_c7_s2", 20261222, 1790, 2, cells_per_side=7),
        _run("calib_1520_c5_s4", 20261223, 1520, 4, cells_per_side=5),
        _run("calib_1680_a330_s3", 20261224, 1680, 3, ambient_temperature_k=330.0),
        _run("calib_1730_s1", 20261225, 1730, 1),
        _run("calib_1850_s4", 20261226, 1850, 4),
        _run("calib_1580_a420_s2", 20261227, 1580, 2, ambient_temperature_k=420.0),
        _run("calib_1770_c5_s1", 20261228, 1770, 1, cells_per_side=5),
        _run("calib_1660_c7_s6", 20261229, 1660, 6, cells_per_side=7),
    ],
    "test": [
        _run("test_1535_s1", 20261241, 1535, 1),
        _run("test_1715_c7_s2", 20261242, 1715, 2, cells_per_side=7),
        _run("test_1795_s4", 20261243, 1795, 4),
        _run("test_1635_a345_s3", 20261244, 1635, 3, ambient_temperature_k=345.0),
        _run("test_1870_c8_s1", 20261245, 1870, 1, cells_per_side=8),
    ],
}
# Declared grouping: on lattices whose cells end between the routing domains measured on the 6-cell
# lattice (6/7 converted silica), domain routing picks another conduction law than the scenario's
# classifier for up to a tenth of the pairs, and the teacher has to be one law.
BASE_PARAMS = {"emit_training_rows": True, "conduction_source": "pair", "engine_field_evolution": False,
               "grouping": "declared"}


def engine_command(binary: str, out: Path, seed: int, params: dict) -> list:
    cmd = [binary, "run", SCENARIO, "--seed", str(seed), "--output", str(out)]
    for name, value in sorted({**BASE_PARAMS, **params}.items()):
        cmd += ["--param", f"{name}={json.dumps(value)}"]
    return cmd


def run_engine(binary: str, work: Path, parallel: int = 4) -> list:
    """Run every missing operating point; returns the commands of all of them."""
    work.mkdir(parents=True, exist_ok=True)
    commands, missing = [], []
    for runs in RUNS.values():
        for name, seed, params in runs:
            cmd = engine_command(binary, work / name, seed, params)
            commands.append(" ".join(cmd))
            if not (work / f"{name}.done").exists():
                missing.append((name, cmd))

    def go(item):
        name, cmd = item
        with (work / f"{name}.log").open("w") as log:
            subprocess.run(cmd, stdout=log, stderr=subprocess.STDOUT, check=True)
        (work / f"{name}.done").touch()  # an interrupted run is run again
        print("engine:", name, flush=True)

    with ThreadPoolExecutor(parallel) as pool:
        list(pool.map(go, missing))
    return commands


# ---- recorded lattices ------------------------------------------------------------------------

STATIC = ("melt_fraction", "glass_silica_fraction")  # per-cell facts the coefficients read


def face_pairs(side: int) -> np.ndarray:
    """Face-neighbour pairs (a < b) of a side^3 lattice in the scenario's cell order."""
    index = np.arange(side ** 3).reshape(side, side, side)
    out = [np.stack([index[:-1].ravel(), index[1:].ravel()], 1),
           np.stack([index[:, :-1].ravel(), index[:, 1:].ravel()], 1),
           np.stack([index[:, :, :-1].ravel(), index[:, :, 1:].ravel()], 1)]
    pairs = np.concatenate(out, 0)
    return pairs[np.lexsort((pairs[:, 1], pairs[:, 0]))]


def load_steps(run_dir: Path) -> list:
    steps = []
    with (run_dir / "trech_hook_emits.jsonl").open() as fh:
        for line in fh:
            if "conduction_step_sample" not in line:
                continue
            p = json.loads(line)
            if p.get("tag") != "conduction_step_sample":
                continue
            p = p["payload"]
            steps.append({"dt": float(p["dt_s"]), "pairs": face_pairs(int(p["cells_per_side"])),
                          "before": np.asarray(p["temperature_before_k"], float),
                          "after": np.asarray(p["temperature_after_k"], float),
                          "facts": np.stack([np.asarray(p[n], float) for n in STATIC], 1),
                          "kind": p["kind"]})
    return steps


# ---- the operator -----------------------------------------------------------------------------

# The first layer is `steps_per_fact` narrow tanh steps per cell fact, spread over the fact's range
# [0, 1], plus `smooth` ordinary units. The teacher's conductance jumps where a cell changes
# material; a smooth first layer blurs the jump, and nearly all of the error then sits there.
NETWORK = {"summaries": 4, "steps_per_fact": 16, "step_width": 0.015, "smooth": 12,
           "widths": [24], "iterations": 3000,
           "steps_per_batch": 24, "lr": 0.01, "lr_final_factor": 0.01, "seed": 20261226,
           # Weight of the squared error on the rough patterns (`fit`); chosen on the validation runs
           # from 0.003, 0.01 and 0.03 (at two and three sums all are stable; at one, 0.003 is not).
           "worst_pattern_weight": 0.003}


def place_steps(layer, scale: dict, net: dict) -> None:
    """Start the first layer as steps at evenly spaced values of each cell fact (inputs: the facts
    of the first cell, then any summaries, then the same for the second cell, then the step)."""
    import torch

    side = (layer.in_features - 1) // 2
    with torch.no_grad():
        row = 0
        for member in range(2):
            for f in range(len(STATIC)):
                for k in range(net["steps_per_fact"]):
                    at = (k + 0.5) / net["steps_per_fact"]
                    layer.weight[row] = 0.0
                    layer.weight[row, member * side + f] = float(scale["fact_std"][f]) / net["step_width"]
                    layer.bias[row] = (float(scale["fact_mean"][f]) - at) / net["step_width"]
                    row += 1


def build_model(sums: int, scale: dict, net: dict):
    import torch

    class Stage(torch.nn.Module):
        """Coefficients of one pass: `terms` symmetric ones (g(a,b) + g(b,a)) and, for a sending
        pass, `summaries` directed values (g(a,b) for a, g(b,a) for b)."""

        def __init__(self, inputs: int, terms: int, summaries: int):
            super().__init__()
            first = torch.nn.Linear(inputs, 2 * len(STATIC) * net["steps_per_fact"] + net["smooth"])
            place_steps(first, scale, net)
            layers, width = [first, torch.nn.Tanh()], first.out_features
            for w in net["widths"]:
                layers += [torch.nn.Linear(width, w), torch.nn.SiLU()]
                width = w
            self.body = torch.nn.Sequential(*layers)
            self.coefficient = torch.nn.Linear(width, terms)
            self.summary = torch.nn.Linear(width, summaries) if summaries else None

        def forward(self, ab, ba):
            ga, gb = self.body(ab), self.body(ba)
            k = self.coefficient(ga) + self.coefficient(gb)
            return k, (self.summary(ga), self.summary(gb)) if self.summary is not None else None

    class Operator(torch.nn.Module):
        def __init__(self):
            super().__init__()
            h = net["summaries"]
            self.stages = torch.nn.ModuleList(
                [Stage(2 * len(STATIC) + 1 + (2 * h if s else 0), s + 1, h if s < sums else 0)
                 for s in range(sums + 1)])

        def forward(self, batch):
            t0, facts, a, b, dt, n = (batch[k] for k in ("before", "facts", "a", "b", "dt", "n"))
            levels, summary = [t0], None
            for s, stage in enumerate(self.stages):
                left, right = [facts[a]], [facts[b]]
                if summary is not None:
                    left.append(summary[a])
                    right.append(summary[b])
                fa, fb = torch.cat(left, 1), torch.cat(right, 1)
                k, sent = stage(torch.cat([fa, fb, dt], 1), torch.cat([fb, fa, dt], 1))
                # `before` is one temperature per cell, or several columns of them (same coefficients).
                k = k * scale["coefficient"]
                flow = sum((k[:, r] if v.dim() == 1 else k[:, r, None]) * (v[b] - v[a]) for r, v in enumerate(levels))
                received = torch.zeros((n,) + flow.shape[1:], dtype=flow.dtype).index_add(0, a, flow).index_add(0, b, -flow)
                if s == len(self.stages) - 1:
                    return received
                levels.append(received * scale["step_s"])  # a sum in kelvin, like its first term
                sent_a, sent_b = sent
                summary = (torch.zeros(n, sent_a.shape[1], dtype=flow.dtype)
                           .index_add(0, a, sent_a).index_add(0, b, sent_b))

    return Operator().double()


def tensors(steps: list, scale: dict) -> dict:
    import torch

    offset, a, b, dt, cell_dt = 0, [], [], [], []
    for s in steps:
        a.append(s["pairs"][:, 0] + offset)
        b.append(s["pairs"][:, 1] + offset)
        dt.append(np.full(len(s["pairs"]), s["dt"]))
        cell_dt.append(np.full(len(s["before"]), s["dt"]))
        offset += len(s["before"])
    facts = (np.concatenate([s["facts"] for s in steps]) - scale["fact_mean"]) / scale["fact_std"]
    pair_dt = (np.concatenate(dt) - scale["dt_mean"]) / scale["dt_std"]
    return {"before": torch.tensor(np.concatenate([s["before"] for s in steps])),
            "change": torch.tensor(np.concatenate([s["after"] - s["before"] for s in steps])),
            "weight": torch.tensor(np.concatenate(
                [np.full(len(s["before"]), 1.0 / scale["change_rms"][s["dt"]]) for s in steps])),
            "facts": torch.tensor(facts), "a": torch.tensor(np.concatenate(a)),
            "b": torch.tensor(np.concatenate(b)), "dt": torch.tensor(pair_dt)[:, None],
            "cell_dt": torch.tensor(np.concatenate(cell_dt)), "pair_seconds": torch.tensor(np.concatenate(dt)), "n": offset}


def input_scale(steps: list) -> dict:
    facts = np.concatenate([s["facts"] for s in steps])
    dts = np.concatenate([np.full(len(s["pairs"]), s["dt"]) for s in steps])
    rms = {d: float(np.sqrt(np.mean(np.concatenate(
        [(s["after"] - s["before"]) ** 2 for s in steps if s["dt"] == d])))) for d in sorted({s["dt"] for s in steps})}
    return {"fact_mean": facts.mean(0), "fact_std": facts.std(0), "dt_mean": float(dts.mean()),
            "dt_std": float(dts.std()), "change_rms": rms, "coefficient": 0.01, "step_s": 30.0}


def exact_change(batch: dict, conductance, values):
    """exp(-L dt) v - v for each column of `values`: the teacher's law over the whole step, by the
    Chebyshev series of exp on [0, R], R above every lattice's largest rate times its step."""
    import torch

    a, b = batch["a"], batch["b"]
    rate = (conductance * batch["pair_seconds"])[:, None]
    reach = 12.0 * float(rate.max())  # Gershgorin: six faces, twice each
    order = 14 + int(3 * reach)
    # exp(-x) = e^(-R/2) [I0(R/2) + 2 sum_k (-1)^k I_k(R/2) T_k(2x/R - 1)]
    grid = np.cos(np.pi * (np.arange(4 * order) + 0.5) / (4 * order))
    series = [2.0 / len(grid) * float(np.sum(np.exp(-reach * (grid + 1) / 2) * np.cos(k * np.arccos(grid))))
              for k in range(order + 1)]

    def shifted(v):  # (2 L dt / R - 1) v
        flow = rate * (v[b] - v[a])
        return -2.0 / reach * torch.zeros_like(v).index_add(0, a, flow).index_add(0, b, -flow) - v

    last, now = values, shifted(values)
    total = 0.5 * series[0] * last + series[1] * now
    for k in range(2, order + 1):
        last, now = now, 2.0 * shifted(now) - last
        total = total + series[k] * now
    return total - values


def pair_conductance(steps: list) -> np.ndarray:
    c = teacher_conductance()
    kinds = [np.asarray([KINDS.index(k) for k in s["kind"]]) for s in steps]
    return np.concatenate([c[k[s["pairs"][:, 0]], k[s["pairs"][:, 1]]] for s, k in zip(steps, kinds)])


def fit(sums: int, train: list, valid: list, scale: dict, net: dict = NETWORK, log=None):
    """Mini-batches of whole lattices; keeps the parameters that did best on the validation runs.

    A furnace only ever shows smooth temperatures, so a fit to them alone leaves the response to a
    rough pattern free, and a step repeated many times amplifies such a pattern without bound. Each
    training lattice therefore carries one more temperature field: the pattern of unit size on which
    the operator is most wrong. Every visit replaces it by the error it made (power iteration on
    operator minus exact step), so it keeps finding the worst pattern of the current operator. The
    target is the teacher's law over the whole step (`exact_change`)."""
    import torch

    torch.manual_seed(net["seed"])
    rng = np.random.default_rng(net["seed"])
    model = build_model(sums, scale, net)
    opt = torch.optim.Adam(model.parameters(), lr=net["lr"])
    sched = torch.optim.lr_scheduler.ExponentialLR(
        opt, gamma=net["lr_final_factor"] ** (1.0 / net["iterations"]))
    held = tensors(valid, scale)
    worst = [rng.normal(size=len(s["before"])) for s in train]
    rough = net["worst_pattern_weight"]
    unit = lambda v: v / max(float(np.sqrt(np.mean(v ** 2))), 1e-300)

    def loss_of(batch):
        return torch.mean(((model(batch) * batch["cell_dt"] - batch["change"]) * batch["weight"]) ** 2)

    def loss_with_patterns(chosen):
        steps = [train[i] for i in chosen]
        batch = tensors(steps, scale)
        fields = torch.tensor(np.concatenate([np.stack([unit(worst[i]), unit(rng.normal(size=len(worst[i])))], 1) for i in chosen]))
        change = batch["change"][:, None]
        got = model({**batch, "before": torch.cat([batch["before"][:, None], fields], 1)}) * batch["cell_dt"][:, None]
        error = got[:, 1:] - exact_change(batch, torch.tensor(pair_conductance(steps)), fields)
        parts = torch.split(error.detach()[:, 0], [len(s["before"]) for s in steps])
        for i, part in zip(chosen, parts):
            worst[i] = part.numpy().copy()
        smooth = torch.mean(((got[:, 0] - change[:, 0]) * batch["weight"]) ** 2)
        return smooth + rough * torch.mean(error ** 2), smooth

    best, best_state, order = float("inf"), None, []
    for it in range(net["iterations"]):
        if len(order) < net["steps_per_batch"]:
            order = list(rng.permutation(len(train)))
        chosen, order = order[:net["steps_per_batch"]], order[net["steps_per_batch"]:]
        opt.zero_grad()
        total, loss = loss_with_patterns(chosen) if rough else (loss_of(tensors([train[i] for i in chosen], scale)),) * 2
        total.backward()
        opt.step()
        sched.step()
        if it % 50 == 49:
            with torch.no_grad():
                v = float(loss_of(held))
            if v < best:
                best, best_state = v, {k: t.clone() for k, t in model.state_dict().items()}
            if log and it % 500 == 499:
                log(f"sums={sums} it={it + 1} train={loss.item():.3e} valid={v:.3e} best={best:.3e}")
    model.load_state_dict(best_state)
    return model, best


def step_matrix(rates, step: dict) -> np.ndarray:
    """The whole step as a matrix on the lattice's temperatures. `rates(step, columns)` gives every
    cell's rate for each column of temperatures; the operator is linear, so unit columns suffice."""
    n = len(step["before"])
    return np.eye(n) + step["dt"] * rates(step, np.eye(n))


def amplification(matrix: np.ndarray) -> float:
    """By how much repeating the step multiplies its fastest-growing pattern, per step (largest
    eigenvalue in size). The uniform temperature, which conduction keeps exactly, is left out."""
    n = len(matrix)
    return float(np.max(np.abs(np.linalg.eigvals(matrix - np.full((n, n), 1.0 / n)))))


def cell_errors(model, steps: list, scale: dict) -> np.ndarray:
    import torch

    batch = tensors(steps, scale)
    with torch.no_grad():
        return (model(batch) * batch["cell_dt"] - batch["change"]).numpy()


# ---- export: one basis-head model per pass --------------------------------------------------------

def sum_name(level: int) -> str:
    return f"heat_{level}"


def summary_name(level: int, k: int) -> str:
    return f"near_{level}_{k}"


def stage_io(s: int, sums: int, summaries: int) -> dict:
    """Named inputs and outputs of pass `s` (0 first)."""
    member = list(STATIC) + ([summary_name(s, k) for k in range(summaries)] if s else [])
    carried = ["temperature_k"] + [sum_name(r) for r in range(1, s + 1)]
    outputs = ["d_temperature_k_dt"] if s == sums else (
        [f"to_{m}_{sum_name(s + 1)}" for m in "ab"] +
        [f"to_{m}_{summary_name(s + 1, k)}" for m in "ab" for k in range(summaries)])
    return {"network_inputs": [f"a_{n}" for n in member] + [f"b_{n}" for n in member] + ["dt"],
            "terms": [f"{m}_{n}" for n in carried for m in "ab"], "outputs": outputs, "member": len(member)}


def export_stage(stage, s: int, sums: int, scale: dict, net: dict, summary_scale) -> dict:
    """The pass as one basis-head network. Its hidden layers hold the trained body twice, once on
    the inputs as given and once with the two cells swapped, so g(a,b) and g(b,a) are computed side
    by side. The coefficients of T_a and T_b are one row and its negative: equal temperatures give
    exactly no flow, and the two members' messages are exact opposites."""
    io = stage_io(s, sums, net["summaries"])
    side = io["member"]
    get = lambda t: t.detach().numpy().astype(float)
    linears = [m for m in stage.body if m.__class__.__name__ == "Linear"]
    acts = [m.__class__.__name__.lower() for m in stage.body if m.__class__.__name__ != "Linear"]
    mean = np.concatenate([scale["fact_mean"], summary_scale[0] if s else np.zeros(0)])
    std = np.concatenate([scale["fact_std"], summary_scale[1] if s else np.zeros(0)])
    layers = []
    for i, (linear, act) in enumerate(zip(linears, acts)):
        w, bias = get(linear.weight), get(linear.bias)
        if i == 0:
            if s:  # the fit read raw summaries; the file standardises them like any input
                for m in range(2):
                    block = slice(m * side + len(STATIC), (m + 1) * side)
                    bias = bias + w[:, block] @ summary_scale[0]
                    w[:, block] = w[:, block] * summary_scale[1]
            swapped = np.concatenate([w[:, side:2 * side], w[:, :side], w[:, 2 * side:]], 1)
            w, bias = np.concatenate([w, swapped], 0), np.concatenate([bias, bias])
        else:
            z = np.zeros_like(w)
            w, bias = np.block([[w, z], [z, w]]), np.concatenate([bias, bias])
        layers.append({"weights": w.tolist(), "bias": bias.tolist(), "activation": act})
    c, c0 = get(stage.coefficient.weight), get(stage.coefficient.bias)
    rows, biases, stds, outputs = [], [], [], []
    unit = scale["coefficient"] * (1.0 if s == sums else scale["step_s"])
    for sign in ((1.0,) if s == sums else (1.0, -1.0)):
        for r in range(s + 1):
            for member_sign in (-1.0, 1.0):  # coefficient of the carried value of a, then of b
                rows.append(sign * member_sign * np.concatenate([c[r], c[r]]))
                biases.append(sign * member_sign * 2.0 * c0[r])
                stds.append(unit)
        outputs.append({"terms": io["terms"], "bias": False})
    if s < sums:
        w, bias = get(stage.summary.weight), get(stage.summary.bias)
        for m in range(2):
            for k in range(net["summaries"]):
                zero = np.zeros_like(w[k])
                rows.append(np.concatenate([w[k], zero] if m == 0 else [zero, w[k]]))
                biases.append(bias[k])
                stds.append(1.0)
                outputs.append({"terms": [], "bias": True})
    layers.append({"weights": np.asarray(rows).tolist(), "bias": [float(b) for b in biases], "activation": "none"})
    network = {"layers": layers,
               "basis": {"network_inputs": io["network_inputs"], "outputs": outputs,
                         "channel_mean": [0.0] * len(stds), "channel_std": [float(v) for v in stds]}}
    net_mean = np.concatenate([mean, mean, [scale["dt_mean"]]])
    net_std = np.concatenate([std, std, [scale["dt_std"]]])
    return {**io, "network": network, "input_mean": net_mean, "input_std": net_std}


def run_exported(stages: list, steps: list, summaries: int) -> dict:
    """Run the exported files' arithmetic (basis_head.predict_basis_np) pass by pass, as
    ctx.interact does. Returns the per-face rates, the per-cell rates and every pass's inputs."""
    from trech_torch import basis_head

    offset, a, b, dt = 0, [], [], []
    for s in steps:
        a.append(s["pairs"][:, 0] + offset)
        b.append(s["pairs"][:, 1] + offset)
        dt.append(np.full(len(s["pairs"]), s["dt"]))
        offset += len(s["before"])
    a, b, dt = np.concatenate(a), np.concatenate(b), np.concatenate(dt)
    cell = {"temperature_k": np.concatenate([s["before"] for s in steps])}
    for f, name in enumerate(STATIC):
        cell[name] = np.concatenate([s["facts"][:, f] for s in steps])
    seen = []
    for stage in stages:
        names = stage["network_inputs"] + stage["terms"]
        x = np.stack([dt if n == "dt" else cell[n[2:]][a if n[0] == "a" else b] for n in names], 1)
        seen.append(x)
        pad = np.zeros(len(stage["terms"]))
        y = basis_head.predict_basis_np(x, stage["network"], names, np.concatenate([stage["input_mean"], pad]),
                                        np.concatenate([stage["input_std"], pad + 1.0]))
        for column, out in enumerate(stage["outputs"]):
            if out == "d_temperature_k_dt":
                rate = np.zeros(offset)
                np.add.at(rate, a, y[:, column])
                np.add.at(rate, b, -y[:, column])
                return {"face": y[:, column], "cell": rate, "inputs": seen, "face_dt": dt}
            total = cell.setdefault(out[5:], np.zeros(offset))
            np.add.at(total, a if out[3] == "a" else b, y[:, column])
    raise ValueError("no stage writes the temperature")


def exported_step_matrix(stages: list, step: dict, summaries: int) -> np.ndarray:
    """`step_matrix` of the exported files: one copy of the lattice per unit temperature."""
    def rates(_step, columns):
        n = columns.shape[1]
        cells = run_exported(stages, [{**step, "before": columns[:, c]} for c in range(n)], summaries)["cell"]
        return cells.reshape(n, -1).T
    return step_matrix(rates, step)


# ---- references -----------------------------------------------------------------------------------

TEACHER_DIR = "data/glass_furnace_operators"
KINDS = ("batch_solid", "melt", "glass")


def teacher_conductance() -> np.ndarray:
    """Per material pair, the teacher's declared rate per kelvin of difference (1/s)."""
    c = np.zeros((3, 3))
    for i, p in enumerate(KINDS):
        for j, q in enumerate(KINDS):
            model = json.loads(Path(TEACHER_DIR, f"conduction_{'__'.join(sorted((p, q)))}.json").read_text())
            c[i, j] = np.asarray(model["layers"][0]["weights"])[0][1] / model["input_std"][1]
    return c


def exact_face_rates(steps: list) -> np.ndarray:
    """Time-averaged rate through every face over the step, from the exact solution of the
    teacher's law with the recorded materials (matrix exponential, no time stepping). The fit
    never sees these rates: they grade each face and set the last pass's error bar."""
    c, out = teacher_conductance(), []
    for s in steps:
        kind = np.asarray([KINDS.index(k) for k in s["kind"]])
        a, b = s["pairs"][:, 0], s["pairs"][:, 1]
        k = c[kind[a], kind[b]]
        lap = np.zeros((len(kind),) * 2)
        for i, j, v in ((a, a, k), (b, b, k), (a, b, -k), (b, a, -k)):
            np.add.at(lap, (i, j), v)
        w, v = np.linalg.eigh(lap)
        x = np.maximum(w * s["dt"], 1e-12)
        mean_t = v @ (-np.expm1(-x) / x * (v.T @ s["before"]))
        out.append(k * (mean_t[b] - mean_t[a]))
    return np.concatenate(out)


def explicit_errors(steps: list, inner: int) -> np.ndarray:
    """Per-cell error (K) of the teacher's own law taken in `inner` equal explicit steps."""
    c, out = teacher_conductance(), []
    for s in steps:
        kind = np.asarray([KINDS.index(k) for k in s["kind"]])
        a, b = s["pairs"][:, 0], s["pairs"][:, 1]
        k, t = c[kind[a], kind[b]] * s["dt"] / inner, s["before"].copy()
        for _ in range(inner):
            flow = k * (t[b] - t[a])
            np.add.at(t, a, flow)
            np.add.at(t, b, -flow)
        out.append(t - s["after"])
    return np.concatenate(out)


# ---- build ----------------------------------------------------------------------------------------

OUT_DIR = "data/glass_furnace_conduction_passes"


def load_split(work: Path, split: str) -> list:
    """[(run name, steps)] of one split."""
    return [(name, load_steps(work / name)) for name, _s, _p in RUNS[split]]


def rms(e: np.ndarray) -> float:
    return float(np.sqrt(np.mean(e ** 2)))


def fit_depth(work: str, sums: int, iterations: int, threads: int) -> dict:
    """Fit one depth and return its exported stages with its validation loss (one process)."""
    import torch

    torch.set_num_threads(threads)
    net = {**NETWORK, "sums": sums, "iterations": iterations}
    train = [s for _n, steps in load_split(Path(work), "train") for s in steps]
    valid = [s for _n, steps in load_split(Path(work), "validation") for s in steps]
    scale = input_scale(train)
    model, best = fit(sums, train, valid, scale, net, lambda text: print(text, flush=True))
    batch = tensors(train, scale)
    # The summaries' scale, measured on the training lattices pass by pass with the torch model.
    summary_scales, stages = [None], []
    with torch.no_grad():
        for s in range(sums):
            values = summaries_after(model, batch, s)
            std = values.std(0)
            summary_scales.append((values.mean(0), np.where(std < 1e-12, 1.0, std)))
    for s, stage in enumerate(model.stages):
        stages.append(export_stage(stage, s, sums, scale, net, summary_scales[s]))
    # The files must repeat the trained model: compare both on the validation lattices.
    exported = run_exported(stages, valid, net["summaries"])
    with torch.no_grad():
        direct = model(tensors(valid, scale)).numpy()
    return {"sums": sums, "validation_loss": best, "stages": stages, "network": net,
            "export_max_gap_k_per_s": float(np.max(np.abs(exported["cell"] - direct))),
            "parameters": int(sum(p.numel() for p in model.parameters()))}


def summaries_after(model, batch: dict, last: int) -> np.ndarray:
    """The per-cell summaries that pass `last` sends, on a batch."""
    import torch

    facts, a, b, dt, n = (batch[k] for k in ("facts", "a", "b", "dt", "n"))
    summary = None
    for s in range(last + 1):
        left, right = [facts[a]], [facts[b]]
        if summary is not None:
            left.append(summary[a])
            right.append(summary[b])
        fa, fb = torch.cat(left, 1), torch.cat(right, 1)
        _k, (to_a, to_b) = model.stages[s](torch.cat([fa, fb, dt], 1), torch.cat([fb, fa, dt], 1))
        summary = torch.zeros(n, to_a.shape[1], dtype=to_a.dtype).index_add(0, a, to_a).index_add(0, b, to_b)
    return summary.numpy()


STEP_LENGTHS = (10.0, 15.0, 20.0, 30.0, 40.0, 50.0, 60.0)  # 40 and 50 s are in no run


def amplification_by_step(stages: list, runs: list, per_run: int = 3) -> dict:
    """The largest `amplification` at each step length over lattices spread through every run."""
    out = {}
    for dt in STEP_LENGTHS:
        out[f"{dt:g}s"] = max(amplification(exported_step_matrix(stages, {**steps[i], "dt": dt}, NETWORK["summaries"]))
                              for _name, steps in runs
                              for i in np.linspace(0, len(steps) - 1, per_run + 2).astype(int)[1:-1])
    return out


def learned_errors(stages: list, steps: list) -> np.ndarray:
    """Per-cell temperature error (K) of the exported stages over each recorded step."""
    rate = run_exported(stages, steps, NETWORK["summaries"])["cell"]
    dt = np.concatenate([np.full(len(s["before"]), s["dt"]) for s in steps])
    return rate * dt - np.concatenate([s["after"] - s["before"] for s in steps])


def main(argv=None) -> int:
    from trech_torch import basis_head
    from trech_torch import train_surrogate as ts

    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--binary", default="build/rel/trech")
    ap.add_argument("--work", default="build/glass_conduction_passes")
    ap.add_argument("--depths", default="0,1,2,3", help="numbers of message sums to compare")
    ap.add_argument("--iterations", type=int, default=NETWORK["iterations"])
    ap.add_argument("--processes", type=int, default=4)
    ap.add_argument("--out", default=OUT_DIR)
    args = ap.parse_args(argv)
    work = Path(args.work)
    commands = run_engine(args.binary, work)
    depths = [int(d) for d in args.depths.split(",")]
    with ProcessPoolExecutor(min(args.processes, len(depths)), mp_context=get_context("spawn")) as pool:
        fits = list(pool.map(fit_depth, [args.work] * len(depths), depths, [args.iterations] * len(depths),
                             [2] * len(depths)))
    # Only a depth whose step, repeated, amplifies no pattern on the validation lattices can be
    # chosen. Of those, the shallowest within 10% of the best validation loss: a further pass costs
    # a model evaluation per pair and has to earn it. Test runs play no part in the choice.
    valid = load_split(work, "validation")
    for f in fits:
        f["validation_amplification"] = amplification_by_step(f["stages"], valid)
    stable = [f for f in fits if max(f["validation_amplification"].values()) <= 1.0]
    if not stable:
        raise SystemExit(f"every depth amplifies some pattern: {[f['validation_amplification'] for f in fits]}")
    limit = 1.1 * min(f["validation_loss"] for f in stable)
    chosen = next(f for f in stable if f["validation_loss"] <= limit)
    print("chosen sums:", chosen["sums"], {f["sums"]: (f["validation_loss"], f["validation_amplification"]) for f in fits},
          flush=True)

    test = load_split(work, "test")
    table = {}
    for name, steps in test:
        row = {"dt_s": steps[0]["dt"], "cells": int(sum(len(s["before"]) for s in steps)),
               "change_rms_k": rms(np.concatenate([s["after"] - s["before"] for s in steps]))}
        for n in (1, 2, 4, 8, 16):
            row[f"explicit_{n}_steps_rms_k"] = rms(explicit_errors(steps, n))
        for f in fits:
            e = learned_errors(f["stages"], steps)
            row[f"learned_{f['sums']}_sums_rms_k"] = rms(e)
            row[f"learned_{f['sums']}_sums_max_k"] = float(np.max(np.abs(e)))
        table[name] = row

    # Face by face against the exact solution of the teacher's law (never shown to the fit).
    out = "d_temperature_k_dt"
    test_steps = [s for _n, steps in test for s in steps]
    face_test = run_exported(chosen["stages"], test_steps, NETWORK["summaries"])
    exact_test = exact_face_rates(test_steps)
    face = ts.evaluate(exact_test[:, None], face_test["face"][:, None], [out])
    calibration = load_split(work, "calibration")
    cal_true, cal_pred, groups = [], [], []
    for r, (_name, steps) in enumerate(calibration):
        cal_true.append(exact_face_rates(steps))
        cal_pred.append(run_exported(chosen["stages"], steps, NETWORK["summaries"])["face"])
        groups.append(np.full(len(cal_true[-1]), r))
    interval = ts.calibration_interval(np.concatenate(cal_true)[:, None], np.concatenate(cal_pred)[:, None],
                                       [out], 0.9, [f"{args.work}/{n}" for n, _s in calibration],
                                       groups=np.concatenate(groups))
    interval["target"] = "rate through each face, against the exact solution of the teacher's law"
    half = interval["half_width"][out]
    report = {"per_face_vs_exact": face[out], "faces": int(len(exact_test)),
              "face_interval_test_coverage": float(np.mean(np.abs(exact_test - face_test["face"]) <= half)),
              "test_amplification": amplification_by_step(chosen["stages"], test),
              "test_runs": table}

    train_runs = [f"{args.work}/{n}" for n, _s, _p in RUNS["train"]]
    train_inputs = run_exported(chosen["stages"], [s for _n, st in load_split(work, "train") for s in st],
                                NETWORK["summaries"])["inputs"]
    out_dir = Path(args.out)
    out_dir.mkdir(parents=True, exist_ok=True)
    for s, stage in enumerate(chosen["stages"]):
        last = s == chosen["sums"]
        names = stage["network_inputs"] + stage["terms"]
        x = train_inputs[s]
        mean = np.concatenate([stage["input_mean"], x[:, len(stage["network_inputs"]):].mean(0)])
        std = np.concatenate([stage["input_std"], x[:, len(stage["network_inputs"]):].std(0)])
        # Both orders of every pair: the engine may call either cell `a`.
        order = [names.index(("b" if n[0] == "a" else "a") + n[1:]) if n != "dt" else names.index(n) for n in names]
        domain = ts.input_domain(np.concatenate([x, x[:, order]], 0), (mean, std, None, None),
                                 term_mask=basis_head.term_mask(names, stage["network"]))
        note = {"description": (
                    "Last pass of the message-passing conduction: the time-averaged rate through one face over the "
                    "step, from the two cells' temperatures and the per-cell message sums of the earlier passes."
                    if last else
                    f"Pass {s + 1} of the message-passing conduction: the messages one face sends to its two cells. "
                    "The engine sums them per cell. A hidden stage has no target of its own; it is graded through "
                    "the last pass (exchange.json).") +
                    " Linear in temperature by construction, equal and opposite, no flow at equal temperatures.",
                "teacher": "glass_from_sand pair conduction resolved in 256 steps per output tick "
                           "(conduction_inner_steps; data/glass_furnace_operators/conduction_*)",
                "measured": False, "operator_role": "cell_conduction_passes"}
        if last:
            note["report"] = report
        meta = {"runs": train_runs, "validation_runs": [f"{args.work}/{n}" for n, _s, _p in RUNS["validation"]],
                "source": "hook_emits", "tag": "conduction_step_sample",
                "model_kind": f"pass {s + 1} of {chosen['sums'] + 1}, message-passing network trained end to end",
                "seed": NETWORK["seed"], "best_validation_loss": chosen["validation_loss"]}
        path = out_dir / ("exchange.json" if last else f"send_{s + 1}.json")
        ts.write_generic_json(path, names, stage["outputs"], (mean, std, None, None), stage["network"], meta,
                              domain=domain, scale_bands=["meso"],
                              holdout=ts.holdout_block({out: face[out]}, len(exact_test)) if last else None,
                              note=note, interval=interval if last else None)
        problems = basis_head.structure_problems(json.loads(path.read_text()))
        if problems:
            raise SystemExit(f"{path}: {problems}")
    record = {"schema": "trech_model_build_record_v1",
              "builder": "tools/torch/build_glass_message_passing_conduction.py",
              "scenario": SCENARIO, "base_params": BASE_PARAMS, "cwd": "repository root",
              "env": {"PYTHONPATH": "tools/torch"}, "engine_commands": commands,
              "runs": {k: [{"name": n, "seed": s, "params": p} for n, s, p in v] for k, v in RUNS.items()},
              "network": {**NETWORK, "iterations": args.iterations, "sums": chosen["sums"]},
              "depths": [{k: f[k] for k in ("sums", "validation_loss", "validation_amplification", "parameters", "export_max_gap_k_per_s")}
                         for f in fits],
              "depth_rule": "shallowest depth within 10% of the best validation loss, among those that amplify no "
                            "pattern on the validation lattices at any step length", "report": report}
    (out_dir / "build_record.json").write_text(json.dumps(record, indent=1) + "\n", encoding="utf-8")
    print(json.dumps({"depths": record["depths"], "report": report}, indent=1))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
