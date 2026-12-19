"""Representation scheduling from measured CPU and GPU frame cost; no simulated state."""
from __future__ import annotations

from dataclasses import dataclass
import math
import os
from typing import Optional


def suggested_memory_mib() -> int:
    """Conservative working allowance, with a portable fallback."""
    try:
        total = os.sysconf("SC_PHYS_PAGES") * os.sysconf("SC_PAGE_SIZE") / 2**20
        return int(max(64, min(1024, total / 32)))
    except (ValueError, OSError, AttributeError):
        return 256


@dataclass
class RenderBudget:
    adaptive: bool = True
    target_fps: int = 60
    detail: float = 1.0
    memory_mib: int = 256
    frame_seconds_ewma: float = 0.0
    observations: int = 0
    # Sampled GPU pass time (timestamp queries); 0 until the device reports one.
    gpu_frame_seconds_ewma: float = 0.0
    gpu_observations: int = 0
    merge_radius_scale: float = 1.0

    def __post_init__(self):
        if not math.isfinite(self.merge_radius_scale) or not .5 <= self.merge_radius_scale <= 2:
            raise ValueError('Merge radius scale must be finite and in [0.5, 2]')

    def observe(self, seconds: float) -> bool:
        if not math.isfinite(seconds) or seconds <= 0:
            return False
        self.frame_seconds_ewma = (seconds if self.observations == 0 else
                                   0.25 * seconds + 0.75 * self.frame_seconds_ewma)
        self.observations += 1
        if not self.adaptive or self.observations % 8:
            return False
        ratio = self.cost_seconds() * max(1, self.target_fps)
        previous = self.detail
        if ratio > 1.15:
            self.detail = max(0.125, self.detail * max(0.65, ratio ** -0.5))
        elif ratio < 0.65:
            self.detail = min(8.0, self.detail * 1.12)
        return abs(previous - self.detail) > 1e-6

    def observe_gpu(self, seconds: Optional[float]) -> None:
        """Fold in one sampled GPU pass time. CPU submission and GPU execution overlap, so the
        frame is bounded by the slower of the two, not their sum."""
        if seconds is None or not math.isfinite(seconds) or seconds <= 0:
            return
        self.gpu_frame_seconds_ewma = (seconds if self.gpu_observations == 0 else
                                       0.25 * seconds + 0.75 * self.gpu_frame_seconds_ewma)
        self.gpu_observations += 1

    def cost_seconds(self) -> float:
        """Frame cost the detail control schedules on: the slower of CPU and measured GPU time."""
        return max(self.frame_seconds_ewma, self.gpu_frame_seconds_ewma if self.gpu_observations else 0.0)

    def trajectory_limits(self) -> tuple[int, int]:
        # Conservative allowances for Python lists + numpy copies + GPU buffers.
        memory = max(16, self.memory_mib) * 2**20
        return max(1, memory // 32768), max(1, memory // 512)

    def cache_frames(self, bytes_per_frame: int) -> int:
        return max(1, min(8, int(max(16, self.memory_mib) * 2**20 /
                                 max(1, bytes_per_frame * 4))))

    def to_dict(self) -> dict:
        return {
            "adaptive_rendering": self.adaptive,
            "render_detail_factor": self.detail,
            "render_target_fps": self.target_fps,
            "preview_memory_budget_mib": self.memory_mib,
            "cpu_frame_seconds_ewma": self.frame_seconds_ewma,
            "gpu_frame_seconds_ewma": self.gpu_frame_seconds_ewma if self.gpu_observations else None,
            "gpu_frame_observations": self.gpu_observations,
            "render_timing_source": ("max(CPU preparation and submission, sampled GPU pass timestamps)"
                                     if self.gpu_observations else
                                     "CPU preparation and submission; GPU time unmeasured"),
            # The renderer reports Studio's measured GPU use (gpu_memory_source); free VRAM has no
            # WebGPU query, so the allowance itself stays a RAM-based choice.
            "memory_allowance_source": "RAM-based (free VRAM has no WebGPU query); cached GPU frames are trimmed to it by measured use",
            "representation_only": True,
            "merge_radius_scale": self.merge_radius_scale,
            "merge_radius_scope": "display Gaussian width only; recorded membership and positions unchanged",
        }
