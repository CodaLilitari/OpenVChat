"""Readers and writers for Microsoft V-Chat 2.0's file formats.

Pure Python with no dependencies, so it also runs inside Blender. The formats
themselves are described in docs/formats.md.
"""
from ._binary import FormatError

__all__ = ["FormatError"]
