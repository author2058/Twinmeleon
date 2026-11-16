"""Generate with ReShade's pinned XML and GLAD's bundled auxiliary headers."""
import pathlib
import runpy
import sys

sys.path.insert(0, str(pathlib.Path.cwd()))
sys.modules["markupsafe._speedups"] = None
import glad.files

original_open = glad.files.open_local


def open_pinned(name, *args, **kwargs):
    if name in {"gl.xml", "wgl.xml", "vk.xml"}:
        return (pathlib.Path.cwd().parent / "khronos" / name).open(*args, **kwargs)
    return original_open(name, *args, **kwargs)


glad.files.open_local = open_pinned
runpy.run_module("glad", run_name="__main__")
