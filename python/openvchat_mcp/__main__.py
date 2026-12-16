"""python -m openvchat_mcp: serves OpenVChat's tools over standard input and output."""
import os
import sys

if __package__ in (None, ""):        # run as a file: make the python folder importable
    sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

from openvchat_mcp import __version__  # noqa: E402
from openvchat_mcp.server import Server  # noqa: E402
from openvchat_mcp.tools import TOOLS  # noqa: E402

INSTRUCTIONS = """OpenVChat: Microsoft V-Chat 2.0's worlds and avatars, for agents.

- Worlds are folders holding Data\\world.wdb, textures in Images and hotlinks. Any tool that takes a world
  accepts the folder, its Data folder or the world.wdb file.
- Places use V-Chat's axes: x runs east, z north, y up. Bearings are compass degrees: 0 north, 90 east.
- To get to know a world: describe_world for words and data, map_world for a picture from above.
- To make one: world_example, then build_world, then check_world (or map_world to look at it).
- Avatars: describe_avatar shows the twenty frames; make_avatar builds one from pictures."""


def main():
    Server("openvchat", __version__, TOOLS, INSTRUCTIONS).serve()


if __name__ == "__main__":
    main()
