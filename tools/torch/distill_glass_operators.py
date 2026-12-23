#!/usr/bin/env python3
"""Distil the glass-material operators from validation-only teachers.

``js/trech_glass.js`` lifts a declared glass from the element number densities Geant4 gives its
material to the properties a solid object needs. Every model takes those number densities
(atoms/nm3), so the composition the batch chemistry produced decides everything above it:

``glass_network`` (nano, ``ctx.cascade``)
    Atomic packing fraction and bond energy density of the oxide network. Teacher: Makishima and
    Mackenzie's sums over Pauling ion volumes and oxide dissociation energies.
``glass_elastic`` (micro, ``ctx.cascade``)
    Young's modulus and Poisson's ratio from those two. Teacher: Makishima-Mackenzie,
    ``E = 2 Vt G`` and ``nu = 1/2 - 1 / (7.2 Vt)``. Over 155 measured glasses the formula reads low
    (slope 0.87, RMSE 11.5 GPa; Shi et al., Acta Mater. 195 (2020) 252). It is not recalibrated.
``glass_expansion`` (micro, ``ctx.cascade``)
    Linear expansion coefficient. Teacher: Appen's additive oxide factors (20-100 C).
``glass_heat_operator`` (micro, ``ctx.evolve`` assignment, role ``glass_heat_property``)
    Conductivity and heat capacity at a temperature. Teachers: Cahill and Pohl's minimum conductivity
    at the teacher's sound speeds, and Richet's partial molar heat capacities.
``glass_viscosity_soda_lime`` and ``glass_viscosity_borosilicate`` (micro, ``ctx.evolve`` assignment,
    role ``glass_viscosity``)
    log10 viscosity at a temperature. Two models with one role and no declared kind: the engine
    picks by the composition each was trained on. Teachers: Lakatos' composition factors for
    soda-lime-silica glass (his 1972 set; it puts the container glass below at 10^13 P within 1 K
    of its measured curve), and the measured curve of borosilicate 3.3 for that one glass.
``water_wall_film_operator`` (meso, ``ctx.evolve`` assignment, role ``water_wall_film``)
    Film coefficient between a wall and still water. Teacher: turbulent natural convection
    ``Nu = 0.15 Ra^(1/3)`` plus Rohsenow nucleate boiling, limited at the critical heat flux.
``sealed_water_state_operator`` (meso, ``ctx.evolve`` assignment, role ``sealed_water_state``)
    Temperature, absolute pressure and headspace of water sealed in a rigid vessel with air above it,
    from the heat it has taken per kilogram, the share of the vessel it filled when sealed and the
    temperature it was sealed at. Teacher: the IAPWS equations for saturated water and steam
    (Supplementary Release SR1-86(1992), fitted to measured data), dry air as an ideal gas, and the
    energy and mass balance of the closed vessel. No boiling point is assumed: the water stays on its
    saturation line and the pressure follows.
``sealed_water_film_operator`` (meso, ``ctx.evolve`` assignment, role ``sealed_water_film``)
    Film coefficient between a wall and that water. Teacher: turbulent natural convection with the
    properties of saturated water. Boiling is left out: under its own steam and the trapped air the
    water is below its boiling point at any wall a few kelvin hotter.

All teachers are closed-form references (``measured: false``); none runs on a scenario's normal
path. Generated run-shaped datasets live under ``build/``; the portable JSON models and manifests
under ``data/glass_material`` and, for sealed water, ``data/sealed_water`` are source.

    PYTHONPATH=tools/torch python3 tools/torch/distill_glass_operators.py
"""

from __future__ import annotations

import argparse
import json
import math
import random
import shutil
from pathlib import Path
from typing import Callable, Dict, Iterable, List, Tuple

from trech_torch.train_surrogate import main as train_surrogate

Row = Dict[str, float]

K_B = 1.380649e-23      # J/K
HBAR = 1.054571817e-34  # J s
AVOGADRO = 6.02214076e23

MASS = {"O": 15.999, "Si": 28.085, "B": 10.81, "Al": 26.982, "Na": 22.990, "K": 39.098, "Mg": 24.305, "Ca": 40.078}
# oxide: (cation, cations, oxygens)
OXIDES = {"SiO2": ("Si", 1, 2), "B2O3": ("B", 2, 3), "Al2O3": ("Al", 2, 3), "Na2O": ("Na", 2, 1),
          "K2O": ("K", 2, 1), "MgO": ("Mg", 1, 1), "CaO": ("Ca", 1, 1)}
# Pauling radii (angstrom) and oxide dissociation energies per volume (kJ/cm3), Shi et al. 2020.
RADIUS = {"O": 1.35, "Si": 0.26, "Al": 0.39, "Na": 1.02, "K": 1.55, "Mg": 0.66, "Ca": 1.00}
BORON_RADIUS = {3: 0.01, 4: 0.11}
ENERGY = {"SiO2": 64.4, "Al2O3": 133.9, "Na2O": 37.2, "K2O": 23.4, "MgO": 83.7, "CaO": 64.9}
BORON_ENERGY = {3: 16.3, 4: 77.8}
# Partial molar volumes (cm3/mol): only to give sampled compositions a plausible density.
VOLUME = {"SiO2": 26.6, "B2O3": 32.0, "Al2O3": 40.4, "Na2O": 20.2, "K2O": 34.1, "MgO": 12.5, "CaO": 14.4}

ELEMENTS = ["O", "Si", "B", "Al", "Na", "K", "Mg", "Ca"]
DENSITIES = [f"number_density_{e.lower()}_nm3" for e in ELEMENTS]


def normalised(x: Dict[str, float]) -> Dict[str, float]:
    total = sum(x.values())
    return {k: x.get(k, 0.0) / total for k in OXIDES}


def molar_mass(x: Dict[str, float]) -> float:
    return sum(f * (OXIDES[o][1] * MASS[OXIDES[o][0]] + OXIDES[o][2] * MASS["O"]) for o, f in x.items())


def number_densities(x: Dict[str, float], density: float) -> Row:
    """Atoms per nm3, as Geant4 reports them for a material of this composition and density."""
    formula = density / molar_mass(x) * AVOGADRO * 1e-21
    counts = dict.fromkeys(ELEMENTS, 0.0)
    for oxide, f in x.items():
        cation, m, n = OXIDES[oxide]
        counts[cation] += f * m
        counts["O"] += f * n
    return {name: counts[e] * formula for name, e in zip(DENSITIES, ELEMENTS)}


def tetrahedral_boron(x: Dict[str, float]) -> float:
    """Share of four-coordinated boron: one per sodium that no aluminium needs."""
    if x["B2O3"] <= 0:
        return 0.0
    return min(1.0, max(0.0, (x["Na2O"] + x["K2O"] - x["Al2O3"]) / x["B2O3"]))


def network_teacher(x: Dict[str, float], density: float) -> Tuple[float, float]:
    """Makishima-Mackenzie packing fraction and bond energy density (kJ/cm3)."""
    four = tetrahedral_boron(x)
    volume = energy = 0.0
    for oxide, f in x.items():
        cation, m, n = OXIDES[oxide]
        if cation == "B":
            r3 = four * BORON_RADIUS[4] ** 3 + (1 - four) * BORON_RADIUS[3] ** 3
            g = four * BORON_ENERGY[4] + (1 - four) * BORON_ENERGY[3]
        else:
            r3, g = RADIUS[cation] ** 3, ENERGY[oxide]
        volume += f * 4.0 / 3.0 * math.pi * (m * r3 + n * RADIUS["O"] ** 3) * 1e-24 * AVOGADRO
        energy += f * g
    return volume * density / molar_mass(x), energy


def elastic_teacher(packing: float, energy: float) -> Tuple[float, float]:
    return 2.0 * packing * energy, 0.5 - 1.0 / (7.2 * packing)


def expansion_teacher(x: Dict[str, float]) -> float:
    """Appen's additive factors, 1e-6 per kelvin."""
    silica = 100.0 * x["SiO2"]
    total = x["SiO2"] * (10.5 - 0.1 * silica if silica >= 67.0 else 3.8)
    total += 39.5 * x["Na2O"] + (46.5 if x["Na2O"] > 0.01 else 42.0) * x["K2O"] + 13.0 * x["CaO"] + 6.0 * x["MgO"] - 3.0 * x["Al2O3"]
    if x["B2O3"] > 0:
        free = (x["Na2O"] + x["K2O"] + 0.7 * x["CaO"] + 0.3 * x["MgO"] - x["Al2O3"]) / x["B2O3"]
        total += x["B2O3"] * (-1.25 * free if free <= 4.0 else -5.0)
    return total


def _debye(limit: float) -> float:
    steps = 60
    h = limit / steps
    def f(v: float) -> float:
        return v if v < 1e-6 else v ** 3 * math.exp(v) / math.expm1(v) ** 2
    return h / 3.0 * sum((1 if i in (0, steps) else 4 if i % 2 else 2) * f(i * h) for i in range(steps + 1))


def conductivity_teacher(x: Dict[str, float], density: float, t: float) -> float:
    """Cahill-Pohl minimum thermal conductivity, W/(m K)."""
    young, nu = elastic_teacher(*network_teacher(x, density))
    rho = density * 1e3
    shear = young * 1e9 / (2 * (1 + nu))
    longitudinal = young * 1e9 * (1 - nu) / ((1 + nu) * (1 - 2 * nu))
    n = sum(number_densities(x, density).values()) * 1e27
    total = 0.0
    for speed in (math.sqrt(longitudinal / rho), math.sqrt(shear / rho), math.sqrt(shear / rho)):
        theta = speed * HBAR / K_B * (6 * math.pi ** 2 * n) ** (1 / 3)
        total += speed * (t / theta) ** 2 * _debye(theta / t)
    return (math.pi / 6) ** (1 / 3) * K_B * n ** (2 / 3) * total


def _einstein(theta: float, t: float) -> float:
    y = theta / t
    return y * y * math.exp(y) / math.expm1(y) ** 2


def _boron_theta() -> float:
    lo, hi = 100.0, 2000.0
    for _ in range(80):
        mid = 0.5 * (lo + hi)
        lo, hi = (mid, hi) if 124.7 * _einstein(mid, 298.15) > 62.8 else (lo, mid)
    return lo


BORON_THETA = _boron_theta()


def heat_capacity_teacher(x: Dict[str, float], t: float) -> float:
    """Richet's partial molar heat capacities of silicate glass, J/(kg K)."""
    molar = {
        "SiO2": 127.200 - 10.777e-3 * t + 4.3127e5 / t ** 2 - 1463.9 / math.sqrt(t),
        "Na2O": 70.884 + 26.110e-3 * t - 3.5820e5 / t ** 2,
        "CaO": 39.159 + 18.650e-3 * t - 1.5230e5 / t ** 2,
        "Al2O3": 175.491 - 5.839e-3 * t - 13.470e5 / t ** 2 - 1370.0 / math.sqrt(t),
        "K2O": 84.323 + 0.731e-3 * t - 8.298e5 / t ** 2,
        "MgO": 46.704 + 11.220e-3 * t - 13.280e5 / t ** 2,
        "B2O3": 124.7 * _einstein(BORON_THETA, t),
    }
    return sum(f * molar[o] for o, f in x.items()) / molar_mass(x) * 1e3


def lakatos(x: Dict[str, float]) -> Tuple[float, float, float]:
    """A, B, T0 (C) of log10(viscosity in poise) = -A + B / (T - T0)."""
    r = {o: x[o] / x["SiO2"] for o in ("Na2O", "K2O", "CaO", "MgO", "Al2O3")}
    a = 1.4550 - 1.4788 * r["Na2O"] + 0.8350 * r["K2O"] + 1.6030 * r["CaO"] + 5.4936 * r["MgO"] - 1.5183 * r["Al2O3"]
    b = 5736.4 - 6039.7 * r["Na2O"] - 1439.6 * r["K2O"] - 3919.3 * r["CaO"] + 6285.3 * r["MgO"] + 2253.4 * r["Al2O3"]
    t0 = 198.1 - 25.07 * r["Na2O"] - 321.0 * r["K2O"] + 544.3 * r["CaO"] - 384.0 * r["MgO"] + 294.4 * r["Al2O3"]
    return a, b, t0


def film_teacher(wall: float, water: float) -> float:
    """Still water at 1 bar against a wall, W/(m2 K)."""
    mean = min(0.5 * (wall + water), 400.0) - 273.15
    conductivity = 0.565 + 0.00175 * mean - 6.3e-6 * mean * mean
    viscosity = 2.414e-5 * 10 ** (247.8 / (mean + 273.15 - 140.0))
    density = 1000.0 - 0.0036 * (mean - 4.0) ** 2
    expansion = max(1.0e-4, 1e-5 * (0.6 * mean + 9.0))
    diffusivity = conductivity / (density * 4186.0)
    difference = math.sqrt((wall - water) ** 2 + 1.0)
    natural = 0.15 * conductivity * (9.80665 * expansion * difference * density / (viscosity * diffusivity)) ** (1 / 3)
    boiling = 0.0
    if wall > 373.15:
        mu, latent, tension, prandtl = 2.79e-4, 2.257e6, 0.0589, 1.75
        excess = wall - 373.15
        flux = mu * latent * math.sqrt(9.80665 * 957.0 / tension) * (4217.0 * excess / (0.013 * latent * prandtl)) ** 3
        critical = 1.1e6
        boiling = flux / (1.0 + (flux / critical) ** 2) ** 0.5
    return natural + boiling / difference


# IAPWS SR1-86(1992): saturated water and steam from the triple to the critical point.
T_CRITICAL, P_CRITICAL, RHO_CRITICAL = 647.096, 22.064e6, 322.0
R_AIR, CV_AIR, ATMOSPHERE = 287.05, 718.0, 101325.0


def _powers(theta: float, terms: Iterable[Tuple[float, float]]) -> float:
    return sum(a * theta ** e for a, e in terms)


_PRESSURE = [(-7.85951783, 1.0), (1.84408259, 1.5), (-11.7866497, 3.0), (22.6807411, 3.5), (-15.9618719, 4.0), (1.80122502, 7.5)]
_LIQUID = [(1.99274064, 1 / 3), (1.09965342, 2 / 3), (-0.510839303, 5 / 3), (-1.75493479, 16 / 3), (-45.5170352, 43 / 3), (-6.74694450e5, 110 / 3)]
_STEAM = [(-2.03150240, 2 / 6), (-2.68302940, 4 / 6), (-5.38626492, 8 / 6), (-17.2991605, 18 / 6), (-44.7586581, 37 / 6), (-63.9201063, 71 / 6)]


def saturation_pressure(t: float) -> float:
    return P_CRITICAL * math.exp(T_CRITICAL / t * _powers(1.0 - t / T_CRITICAL, _PRESSURE))


def saturated_densities(t: float) -> Tuple[float, float]:
    """Liquid and steam, kg/m3."""
    tau = 1.0 - t / T_CRITICAL
    return RHO_CRITICAL * (1.0 + _powers(tau, _LIQUID)), RHO_CRITICAL * math.exp(_powers(tau, _STEAM))


def saturated_energies(t: float) -> Tuple[float, float]:
    """Internal energy of saturated liquid and steam, J/kg."""
    theta = t / T_CRITICAL
    alpha = 1e3 * (-1135.905627715 - 5.65134998e-8 * theta ** -19 + 2690.66631 * theta + 127.287297 * theta ** 4.5
                   - 135.003439 * theta ** 5 + 0.981825814 * theta ** 54.5)
    slope = (saturation_pressure(t + 0.01) - saturation_pressure(t - 0.01)) / 0.02
    return tuple(alpha + (t * slope - saturation_pressure(t)) / rho for rho in saturated_densities(t))


def sealed_water(t: float, fill: float, sealed_at: float) -> Tuple[float, float, float]:
    """Per m3 of vessel: energy (J), absolute pressure (Pa) and headspace (m3) of the contents at ``t``.

    ``fill`` of the vessel was water at ``sealed_at``; the rest was moist air at one atmosphere.
    """
    liquid0, steam0 = saturated_densities(sealed_at)
    water = fill * liquid0 + (1.0 - fill) * steam0
    air = (1.0 - fill) * (ATMOSPHERE - saturation_pressure(sealed_at)) / (R_AIR * sealed_at)
    liquid, steam = saturated_densities(t)
    head = (liquid - water) / (liquid - steam)
    if not 0.0 < head < 1.0:
        raise ValueError("the vessel is full of one phase")
    u_liquid, u_steam = saturated_energies(t)
    energy = (1.0 - head) * liquid * u_liquid + head * steam * u_steam + air * CV_AIR * t
    return energy, saturation_pressure(t) + air * R_AIR * t / head, head


# Saturated water: temperature (K), heat capacity (J/kgK), viscosity (Pa s), conductivity (W/mK) and
# expansion (1/K), from the usual heat-transfer tables, entered from memory.
_WATER = [(280, 4198, 1422e-6, 0.582, 46e-6), (300, 4179, 855e-6, 0.613, 276e-6), (320, 4180, 577e-6, 0.640, 437e-6),
          (340, 4188, 420e-6, 0.660, 566e-6), (360, 4203, 324e-6, 0.674, 698e-6), (380, 4226, 260e-6, 0.683, 788e-6),
          (400, 4256, 217e-6, 0.688, 896e-6), (420, 4302, 185e-6, 0.688, 1010e-6), (440, 4360, 162e-6, 0.682, 1130e-6),
          (460, 4440, 143e-6, 0.673, 1270e-6), (480, 4530, 129e-6, 0.660, 1430e-6), (500, 4660, 118e-6, 0.642, 1640e-6),
          (520, 4840, 108e-6, 0.621, 1920e-6), (540, 5080, 101e-6, 0.594, 2300e-6), (560, 5430, 94e-6, 0.563, 2850e-6),
          (580, 6000, 88e-6, 0.528, 3700e-6), (600, 7000, 81e-6, 0.497, 5200e-6)]


def sealed_film_teacher(wall: float, water: float) -> float:
    """Natural convection between a wall and water under its own steam, W/(m2 K)."""
    mean = min(max(0.5 * (wall + water), _WATER[0][0]), _WATER[-1][0])
    i = min(len(_WATER) - 2, int((mean - _WATER[0][0]) // 20))
    f = (mean - _WATER[i][0]) / 20.0
    heat, viscosity, conductivity, expansion = (a + f * (b - a) for a, b in zip(_WATER[i][1:], _WATER[i + 1][1:]))
    density = saturated_densities(mean)[0]
    difference = math.sqrt((wall - water) ** 2 + 1.0)
    rayleigh = 9.80665 * expansion * difference * density * density * heat / (viscosity * conductivity)
    return 0.15 * conductivity * rayleigh ** (1 / 3)


def sample_soda_lime(rng: random.Random) -> Dict[str, float]:
    return normalised({"SiO2": rng.uniform(62, 80), "Na2O": rng.uniform(8, 20), "CaO": rng.uniform(4, 15),
                       "MgO": rng.uniform(0, 7), "Al2O3": rng.uniform(0, 3), "K2O": rng.uniform(0, 2)})


def sample_borosilicate(rng: random.Random) -> Dict[str, float]:
    return normalised({"SiO2": rng.uniform(72, 88), "B2O3": rng.uniform(6, 18), "Na2O": rng.uniform(2, 9),
                       "Al2O3": rng.uniform(0, 3), "K2O": rng.uniform(0, 1.5), "CaO": rng.uniform(0, 2), "MgO": 0.0})


def sample_borosilicate_33(rng: random.Random) -> Dict[str, float]:
    """The one glass the measured curve belongs to (81 / 12.5 / 4 / 2.2 wt%), within 6 %."""
    base = {"SiO2": 83.5, "B2O3": 11.1, "Na2O": 4.0, "Al2O3": 1.34, "K2O": 0.04, "CaO": 0.02}
    x = {o: v * rng.uniform(0.94, 1.06) for o, v in base.items()}
    x["K2O"], x["CaO"] = rng.uniform(0, 0.15), rng.uniform(0, 0.15)
    return normalised(x)


def sampled_density(rng: random.Random, x: Dict[str, float]) -> float:
    return molar_mass(x) / sum(f * VOLUME[o] for o, f in x.items()) * rng.uniform(0.95, 1.05)


def either(rng: random.Random) -> Dict[str, float]:
    return sample_soda_lime(rng) if rng.random() < 0.55 else sample_borosilicate(rng)


def network_rows(rng: random.Random) -> Row:
    x = either(rng)
    density = sampled_density(rng, x)
    packing, energy = network_teacher(x, density)
    return {**number_densities(x, density), "packing_fraction": packing, "bond_energy_density_kj_cm3": energy}


def elastic_rows(rng: random.Random) -> Row:
    packing, energy = rng.uniform(0.44, 0.58), rng.uniform(50.0, 72.0)
    young, nu = elastic_teacher(packing, energy)
    return {"packing_fraction": packing, "bond_energy_density_kj_cm3": energy, "young_modulus_gpa": young, "poisson_ratio": nu}


def expansion_rows(rng: random.Random) -> Row:
    x = either(rng)
    return {**number_densities(x, sampled_density(rng, x)), "expansion_ppm_per_k": expansion_teacher(x)}


def heat_rows(rng: random.Random) -> Row:
    x = either(rng)
    density, t = sampled_density(rng, x), rng.uniform(270.0, 1500.0)
    return {**number_densities(x, density), "temperature_k": t,
            "set_conductivity_w_mk": conductivity_teacher(x, density, t), "set_heat_capacity_j_kgk": heat_capacity_teacher(x, t)}


def soda_lime_viscosity_rows(rng: random.Random) -> Row:
    x = sample_soda_lime(rng)
    a, b, t0 = lakatos(x)
    poise = rng.uniform(3.0, 19.0)
    return {**number_densities(x, sampled_density(rng, x)), "temperature_k": t0 + b / (poise + a) + 273.15, "set_log10_viscosity_pa_s": poise - 1.0}


def borosilicate_viscosity_rows(rng: random.Random) -> Row:
    x = sample_borosilicate_33(rng)
    value = rng.uniform(2.0, 18.0)
    return {**number_densities(x, 2.235 * rng.uniform(0.985, 1.015)), "temperature_k": 108.0 + 6668.0 / (value + 2.834) + 273.15,
            "set_log10_viscosity_pa_s": value}


def film_rows(rng: random.Random) -> Row:
    water = rng.uniform(274.0, 375.0)
    wall = water + rng.uniform(-10.0, 30.0) if rng.random() < 0.3 else rng.uniform(274.0, 430.0)
    return {"wall_temperature_k": wall, "water_temperature_k": water, "set_film_w_m2k": film_teacher(wall, water)}


def sealed_state_rows(rng: random.Random) -> Row:
    fill, sealed_at, t = rng.uniform(0.15, 0.62), rng.uniform(275.0, 325.0), rng.uniform(274.0, 592.0)
    t = max(t, sealed_at)
    energy, pressure, head = sealed_water(t, fill, sealed_at)
    water = fill * saturated_densities(sealed_at)[0]
    return {"heat_kj_kg": (energy - sealed_water(sealed_at, fill, sealed_at)[0]) / water * 1e-3, "fill_fraction": fill,
            "seal_temperature_k": sealed_at, "set_temperature_k": t, "set_pressure_mpa": pressure * 1e-6, "set_headspace_fraction": head}


def sealed_film_rows(rng: random.Random) -> Row:
    water = rng.uniform(274.0, 592.0)
    excess = rng.uniform(-5.0, 10.0) if rng.random() < 0.5 else rng.uniform(-15.0, 60.0)
    return {"wall_excess_k": excess, "water_temperature_k": water, "set_film_w_m2k": sealed_film_teacher(water + excess, water)}


# name: (row function, inputs, outputs, characteristic length mm (its scale band), widths, teacher, description, extra)
MODELS = {
    "glass_network": (network_rows, DENSITIES, ["packing_fraction", "bond_energy_density_kj_cm3"], 1e-5, "32,32",
                      "validation-only Makishima-Mackenzie ion packing and bond energy sums",
                      "Nano-band packing fraction and bond energy density of an oxide glass from element number densities.", []),
    "glass_elastic": (elastic_rows, ["packing_fraction", "bond_energy_density_kj_cm3"], ["young_modulus_gpa", "poisson_ratio"], 1e-3, "24,24",
                      "validation-only Makishima-Mackenzie elastic moduli",
                      "Micro-band Young's modulus and Poisson's ratio from the glass network's packing and bond energy.", []),
    "glass_expansion": (expansion_rows, DENSITIES, ["expansion_ppm_per_k"], 1e-3, "48,48",
                        "validation-only Appen additive expansion factors",
                        "Micro-band linear expansion coefficient (20-100 C) from element number densities.", []),
    "glass_heat_operator": (heat_rows, DENSITIES + ["temperature_k"], ["set_conductivity_w_mk", "set_heat_capacity_j_kgk"], 1e-3, "48,48",
                            "validation-only Cahill-Pohl minimum conductivity and Richet partial molar heat capacities",
                            "Micro-band thermal conductivity and heat capacity of a glass at a temperature.", []),
    "glass_viscosity_soda_lime": (soda_lime_viscosity_rows, DENSITIES + ["temperature_k"], ["set_log10_viscosity_pa_s"], 1e-3, "64,64",
                                  "validation-only Lakatos 1972 composition factors",
                                  "Micro-band log10 viscosity (Pa s) of soda-lime-silica glass at a temperature.", []),
    "glass_viscosity_borosilicate": (borosilicate_viscosity_rows, DENSITIES + ["temperature_k"], ["set_log10_viscosity_pa_s"], 1e-3, "32,32",
                                     "validation-only measured VFT curve of borosilicate 3.3 glass",
                                     "Micro-band log10 viscosity (Pa s) of borosilicate 3.3 glass at a temperature.", []),
    "water_wall_film_operator": (film_rows, ["wall_temperature_k", "water_temperature_k"], ["set_film_w_m2k"], 1.0, "48,48",
                                 "validation-only natural convection plus Rohsenow nucleate boiling with a critical flux",
                                 "Meso-band film coefficient between a wall and still water at 1 bar.", ["--log-outputs", "set_film_w_m2k"]),
    "sealed_water_state_operator": (sealed_state_rows, ["heat_kj_kg", "fill_fraction", "seal_temperature_k"],
                                    ["set_temperature_k", "set_pressure_mpa", "set_headspace_fraction"], 1.0, "48,48,48",
                                    "validation-only IAPWS SR1-86(1992) saturation equations with ideal dry air in a closed vessel",
                                    "Meso-band temperature, absolute pressure and headspace of water sealed with air, from the heat it took.",
                                    ["--log-outputs", "set_pressure_mpa"]),
    "sealed_water_film_operator": (sealed_film_rows, ["wall_excess_k", "water_temperature_k"], ["set_film_w_m2k"], 1.0, "48,48",
                                   "validation-only turbulent natural convection of saturated water",
                                   "Meso-band film coefficient between a wall and water under its own steam.", ["--log-outputs", "set_film_w_m2k"]),
}


def _write_jsonl(path: Path, records: Iterable[dict]) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("w", encoding="utf-8") as stream:
        for record in records:
            stream.write(json.dumps(record, separators=(",", ":")) + "\n")


def _make_run(path: Path, rows: List[Row], tag: str, characteristic_mm: float, seed: int) -> None:
    """A run-shaped teacher dataset: the characteristic length tags its dimension-scale band."""
    _write_jsonl(path / "trech_scores.jsonl", [{
        "phase": "run_summary", "n_events": len(rows), "system_volume_mm3": characteristic_mm ** 3,
    }])
    config = {"run": {"nEvents": len(rows), "seed": seed}, "detector": {"worldSizeMm": characteristic_mm},
              "determinism": {"mode": "strict"}}
    _write_jsonl(path / "trech_provenance.jsonl", [{
        "seed": seed, "n_events": len(rows), "determinism_mode": "strict", "config_json": json.dumps(config, separators=(",", ":")),
    }])
    chunk = 512
    _write_jsonl(path / "trech_hook_emits.jsonl", [{
        "phase": "hook_emit", "event_id": begin, "hook": "validation_only_teacher", "tag": tag,
        "payload": {"samples": rows[begin:begin + chunk]},
    } for begin in range(0, len(rows), chunk)])


def train(name: str, work_root: Path, model_root: Path, count: int, epochs: int) -> None:
    make_row, inputs, outputs, length, widths, teacher, description, extra = MODELS[name]
    seed = 2026122300 + list(MODELS).index(name)
    shutil.rmtree(work_root / name, ignore_errors=True)
    for part, offset, size in (("train", 0, count), ("holdout", 100003, max(2000, count // 4))):
        rng = random.Random(seed + offset)
        _make_run(work_root / name / part, [make_row(rng) for _ in range(size)], name, length, seed + offset)
    rc = train_surrogate([
        "--runs", str(work_root / name / "train"), "--validation-runs", str(work_root / name / "holdout"),
        "--source", "hook_emits", "--tag", name, "--expand", "samples",
        "--inputs", ",".join(inputs), "--outputs", ",".join(outputs),
        "--out-json", str(model_root / f"{name}.json"), "--manifest", str(model_root / f"{name}.manifest.json"),
        "--widths", widths, "--epochs", str(epochs), "--lr", "0.004", "--l2", "0", "--lr-final-factor", "0.02",
        "--seed", str(seed), "--teacher", teacher, "--measured", "false", "--note", description, *extra,
    ])
    if rc != 0:
        raise SystemExit(rc)


def anchors() -> None:
    """The teachers at the two glasses the scenario declares, against measured values."""
    weights = {
        "soda-lime container": ({"SiO2": 74, "Na2O": 13, "CaO": 10.5, "Al2O3": 1.3, "K2O": 0.3, "MgO": 0.2}, 2.52),
        "borosilicate 3.3": ({"SiO2": 81, "B2O3": 12.5, "Na2O": 4, "Al2O3": 2.2, "K2O": 0.06, "CaO": 0.02}, 2.235),
    }
    for name, (wt, density) in weights.items():
        x = normalised({o: w / molar_mass({**dict.fromkeys(OXIDES, 0.0), o: 1.0}) for o, w in wt.items()})
        young, nu = elastic_teacher(*network_teacher(x, density))
        print(f"{name}: E {young:.1f} GPa, nu {nu:.3f}, alpha {expansion_teacher(x):.2f} ppm/K, k(300 K) "
              f"{conductivity_teacher(x, density, 300):.2f} W/mK, cp(300 K) {heat_capacity_teacher(x, 300):.0f} J/kgK, "
              f"sampled density {molar_mass(x) / sum(f * VOLUME[o] for o, f in x.items()):.3f} for {density}")
    for t in (293.15, 373.15, 473.15, 573.15):
        (liquid, steam), (u, v) = saturated_densities(t), saturated_energies(t)
        print(f"saturated water at {t} K: {saturation_pressure(t) * 1e-6:.6f} MPa, {liquid:.2f} and {steam:.4f} kg/m3, "
              f"internal energy {u * 1e-3:.1f} and {v * 1e-3:.1f} kJ/kg, film at 5 K {sealed_film_teacher(t + 5, t):.0f} W/m2K")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--work-root", default="build/dev/glass_teachers")
    parser.add_argument("--model-root", default="data", help="holds glass_material/ and sealed_water/")
    parser.add_argument("--epochs", type=int, default=4000)
    parser.add_argument("--rows", type=int, default=16000)
    parser.add_argument("--only", action="append", choices=sorted(MODELS), help="train only this model (repeatable)")
    parser.add_argument("--anchors", action="store_true", help="print the teachers at the declared glasses and stop")
    args = parser.parse_args()
    if args.anchors:
        anchors()
        return 0
    for name in args.only or MODELS:
        model_root = Path(args.model_root).resolve() / ("sealed_water" if name.startswith("sealed_water") else "glass_material")
        model_root.mkdir(parents=True, exist_ok=True)
        train(name, Path(args.work_root).resolve(), model_root, args.rows, args.epochs)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
