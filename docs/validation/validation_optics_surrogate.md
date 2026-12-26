# Refractive index models — tests on materials not trained on

- Panel run: `build/dev/out_optics_panel`
- Trained on 40 materials; the sealed liquids are never trained on.

Each number is the mean of |n − measured n| at 589 nm, over materials the model did not see. The
extractor is the engine's derivation from Geant4 data, the same in every row. The engine's choice
uses *atoms + bonding* where its standard error is below the extractor's rms error (0.194), and the extractor elsewhere.

| Test | extractor | ridge | atoms | atoms + bonding | engine's choice |
|---|---:|---:|---:|---:|---:|
| each material left out | 0.1706 | 0.0464 | 0.0420 | 0.0394 | 0.0403 |
| each material left out, organic only | 0.1780 | 0.0298 | 0.0192 | 0.0195 | 0.0195 |
| each family left out whole | 0.1706 | 0.0640 | 0.1068 | 0.1116 | 0.0757 |
| each family left out whole, organic only | 0.1780 | 0.0363 | 0.0336 | 0.0305 | 0.0477 |
| sealed liquids | 0.1847 | 0.0641 | – | 0.0132 | – |

## Are its error bars right?

On left-out families the raw errors were too small, so every stated error is widened 1.36 times.
The scale was set on those same families, so the family row shows the fit, not a test.

| Test | learned index used | within one error | within two | refused |
|---|---:|---:|---:|---|
| each material left out | 39 of 40 | 69% | 97% | alumina |
| each family left out whole | 30 of 40 | 70% | 90% | teflon, nai, lif, caf2, chloroform, trichloroethylene, tetrachloroethylene, magnesium_oxide, alumina, potassium_iodide |

## Sealed liquids

| Liquid | measured | extractor | ridge | atoms + bonding | off by |
|---|---:|---:|---:|---:|---:|
| pentane | 1.3575 | 1.2173 | 1.3899 | 1.3508 ± 0.0138 | -0.0067 |
| aniline | 1.5863 | 1.2988 | 1.4625 | 1.5458 ± 0.0269 | -0.0405 |
| carbon_tetrachloride | 1.4601 | 1.2563 | 1.4853 | 1.4614 ± 0.0530 | +0.0013 |
| acetone | 1.3588 | 1.2516 | 1.4340 | 1.3545 ± 0.0171 | -0.0043 |

## Every training material, predicted without it

| Material | family | measured | extractor | without this material | without its family |
|---|---|---:|---:|---:|---:|
| air | gas | 1.0003 | 1.0004 | 1.000 ± 0.000 | 1.000 ± 0.000 |
| water | water | 1.3330 | 1.3303 | 1.331 ± 0.070 | 1.331 ± 0.070 |
| ethanol | oxygenated | 1.3611 | 1.2628 | 1.356 ± 0.017 | 1.359 ± 0.023 |
| glycerol | oxygenated | 1.4746 | 1.3797 | 1.508 ± 0.040 | 1.526 ± 0.050 |
| pmma | oxygenated | 1.4910 | 1.3485 | 1.547 ± 0.033 | 1.561 ± 0.041 |
| polyethylene | alkane | 1.5100 | 1.3029 | 1.546 ± 0.018 | 1.568 ± 0.027 |
| polystyrene | aromatic | 1.5900 | 1.3064 | 1.631 ± 0.023 | 1.567 ± 0.034 |
| pvc | chlorinated | 1.5400 | 1.3005 | 1.560 ± 0.038 | 1.532 ± 0.150 |
| teflon | fluoride | 1.3500 | 1.5420 | 1.586 ± 0.116 | 2.510 ± 1.226 (refused) |
| silica | oxide | 1.4580 | 1.4229 | 1.461 ± 0.088 | 1.449 ± 0.185 |
| pyrex | oxide | 1.4740 | 1.4323 | 1.477 ± 0.082 | 1.463 ± 0.178 |
| nai | iodide | 1.7745 | 1.3299 | 1.946 ± 0.151 | 1.586 ± 0.393 (refused) |
| lif | fluoride | 1.3915 | 1.5548 | 1.393 ± 0.188 | 2.504 ± 1.442 (refused) |
| caf2 | fluoride | 1.4338 | 1.4619 | 1.249 ± 0.096 | 2.056 ± 0.800 (refused) |
| hexane | alkane | 1.3727 | 1.2268 | 1.369 ± 0.015 | 1.387 ± 0.019 |
| heptane | alkane | 1.3855 | 1.2333 | 1.382 ± 0.016 | 1.401 ± 0.020 |
| octane | alkane | 1.3974 | 1.2384 | 1.392 ± 0.016 | 1.413 ± 0.020 |
| cyclohexane | alkane | 1.4266 | 1.2563 | 1.437 ± 0.018 | 1.455 ± 0.021 |
| benzene | aromatic | 1.5011 | 1.2593 | 1.484 ± 0.018 | 1.454 ± 0.026 |
| toluene | aromatic | 1.4967 | 1.2601 | 1.475 ± 0.021 | 1.441 ± 0.023 |
| xylene | aromatic | 1.4996 | 1.2639 | 1.475 ± 0.017 | 1.440 ± 0.022 |
| pyridine | aromatic | 1.5092 | 1.2831 | 1.521 ± 0.036 | 1.489 ± 0.035 |
| nitrobenzene | aromatic | 1.5562 | 1.3334 | 1.505 ± 0.045 | 1.518 ± 0.053 |
| chloroform | chlorinated | 1.4459 | 1.2502 | 1.454 ± 0.055 | 1.397 ± 0.219 (refused) |
| dichloroethane | chlorinated | 1.4422 | 1.2509 | 1.424 ± 0.034 | 1.408 ± 0.152 |
| dichlorodiethyl_ether | chlorinated | 1.4510 | 1.2855 | 1.456 ± 0.035 | 1.441 ± 0.110 |
| chlorobenzene | chlorinated | 1.5241 | 1.2706 | 1.505 ± 0.032 | 1.511 ± 0.072 |
| trichloroethylene | chlorinated | 1.4773 | 1.2573 | 1.466 ± 0.052 | 1.419 ± 0.201 (refused) |
| tetrachloroethylene | chlorinated | 1.5053 | 1.2708 | 1.500 ± 0.069 | 1.443 ± 0.238 (refused) |
| methanol | oxygenated | 1.3292 | 1.2650 | 1.334 ± 0.022 | 1.328 ± 0.025 |
| propanol | oxygenated | 1.3862 | 1.2662 | 1.382 ± 0.017 | 1.385 ± 0.022 |
| butanol | oxygenated | 1.3993 | 1.2676 | 1.399 ± 0.018 | 1.400 ± 0.021 |
| diethyl_ether | oxygenated | 1.3526 | 1.2389 | 1.345 ± 0.015 | 1.347 ± 0.018 |
| dimethylformamide | oxygenated | 1.4305 | 1.2946 | 1.408 ± 0.034 | 1.417 ± 0.032 |
| dimethyl_sulfoxide | oxygenated | 1.4783 | 1.2796 | 1.390 ± 0.074 | 1.390 ± 0.076 |
| triethyl_phosphate | oxygenated | 1.4053 | 1.3016 | 1.395 ± 0.036 | 1.415 ± 0.042 |
| magnesium_oxide | oxide | 1.7355 | 1.5001 | 1.570 ± 0.187 | 1.564 ± 0.250 (refused) |
| alumina | oxide | 1.7653 | 1.6247 | 1.870 ± 0.362 (refused) | 1.800 ± 0.391 (refused) |
| calcium_carbonate | oxide | 1.6011 | 1.4599 | 1.570 ± 0.158 | 1.549 ± 0.179 |
| potassium_iodide | iodide | 1.6770 | 1.2615 | 1.551 ± 0.085 | 1.431 ± 0.271 (refused) |
