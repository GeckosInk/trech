"""Studio's own GPU memory, measured from its live wgpu buffers and textures; a display measurement.

WebGPU has no query for free video memory, so Studio cannot know how much the device has left.
It can know exactly what it holds itself: wgpu-py counts every live buffer and texture with its
byte size (``wgpu.diagnostics.object_counts``), adding at creation and subtracting at release.
The sum is process-wide (the viewport and any offscreen capture renderer together) and counts
resource bytes, not the driver's own overhead or other processes. It never touches simulated
state.
"""
from __future__ import annotations

from typing import Optional

SOURCE = ("measured: Studio's live wgpu buffers and textures (process-wide); "
          "free VRAM has no WebGPU query")


def measure() -> Optional[dict]:
    """Live GPU resource bytes and counts, or None when this wgpu-py cannot report them."""
    try:
        import wgpu
        counts = wgpu.diagnostics.object_counts.get_dict()
    except Exception:  # noqa: BLE001 - diagnostics differ across wgpu-py versions
        return None
    buffers = counts.get("Buffer") or {}
    textures = counts.get("Texture") or {}
    if "resource_mem" not in buffers and "resource_mem" not in textures and (buffers or textures):
        return None  # objects are counted but their sizes are not
    buffer_bytes = int(buffers.get("resource_mem", 0) or 0)
    texture_bytes = int(textures.get("resource_mem", 0) or 0)
    return {"buffer_bytes": buffer_bytes, "texture_bytes": texture_bytes,
            "total_bytes": buffer_bytes + texture_bytes,
            "buffers": int(buffers.get("count", 0) or 0), "textures": int(textures.get("count", 0) or 0)}


def info(measured: Optional[dict]) -> dict:
    """Precision-info fields for a measurement (``None``: the reason it is missing)."""
    if measured is None:
        return {"gpu_resource_bytes": None,
                "gpu_memory_source": "unmeasured: this wgpu-py reports no resource sizes; free VRAM has no WebGPU query"}
    return {"gpu_resource_bytes": measured["total_bytes"],
            "gpu_buffer_bytes": measured["buffer_bytes"], "gpu_texture_bytes": measured["texture_bytes"],
            "gpu_buffers": measured["buffers"], "gpu_textures": measured["textures"],
            "gpu_memory_source": SOURCE}
