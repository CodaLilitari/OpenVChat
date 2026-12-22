"""python -m openvchat_mcp: serves OpenVChat's tools over standard input and output,
or over HTTP with --http PORT (add --both to serve stdio as well)."""
import argparse
import os
import sys
import threading

if __package__ in (None, ""):        # run as a file: make the python folder importable
    sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

from openvchat_mcp import __version__  # noqa: E402
from openvchat_mcp.server import Server  # noqa: E402
from openvchat_mcp.tools import MANAGER, TOOLS  # noqa: E402
from vchatfmt import letters  # noqa: E402

INSTRUCTIONS = """OpenVChat: Microsoft V-Chat 2.0's worlds and avatars, for agents.

- Worlds are folders holding Data\\world.wdb, textures in Images and hotlinks. Any tool that takes a world
  accepts the folder, its Data folder or the world.wdb file.
- Places use V-Chat's axes: x runs east, z north, y up. Bearings are compass degrees: 0 north, 90 east.
- To get to know a world: describe_world for words and data, map_world for a picture from above.
- To make one: world_example, then build_world, then check_world (or map_world to look at it).
- Avatars: describe_avatar shows the twenty frames; make_avatar builds one from pictures.
- To be in a world: vchat_connect to an IRC server (give worlds_root so worlds are known), vchat_join
  a channel, then vchat_look, vchat_say, vchat_gesture, vchat_walk, vchat_go_to and vchat_portal.
  vchat_wait listens for what others do; vchat_leave disconnects. Test on your own IRC server: the
  Museum's public server is refused."""


def main(argv=None):
    letters.print_every_letter()
    parser = argparse.ArgumentParser(prog="python -m openvchat_mcp",
                                     description="OpenVChat's MCP server (stdio unless --http).")
    parser.add_argument("--http", type=int, metavar="PORT",
                        help="also/instead serve over HTTP on this port (stateless POST /mcp, "
                             "event stream GET /mcp?session=<id>, /health)")
    parser.add_argument("--host", default="127.0.0.1",
                        help="HTTP bind address (127.0.0.1; anything else needs a token)")
    parser.add_argument("--both", action="store_true", help="serve stdio as well as HTTP")
    parser.add_argument("--http-token", default=os.environ.get("OPENVCHAT_HTTP_TOKEN"),
                        help="bearer token for HTTP (or OPENVCHAT_HTTP_TOKEN)")
    parser.add_argument("--http-tools", choices=("safe", "presence", "read-only", "all"), default="safe",
                        help="which tools HTTP may call (safe: vchat_* and read-only; the default)")
    parser.add_argument("--public-host", help="the tunnel's host name in front of the HTTP listener, "
                                              "accepted in Host and Origin")
    args = parser.parse_args(argv)
    try:
        if args.http is None:
            Server("openvchat", __version__, TOOLS, INSTRUCTIONS).serve()
            return
        from openvchat_mcp import http_transport
        offered = http_transport.filter_tools(TOOLS, args.http_tools)
        httpd = http_transport.make_server(args.host, args.http,
                                           Server("openvchat", __version__, offered, INSTRUCTIONS),
                                           token=args.http_token, public_host=args.public_host,
                                           manager=MANAGER)
        bound_host, bound_port = httpd.server_address[:2]
        print(f"OpenVChat MCP over HTTP at http://{bound_host}:{bound_port}/mcp "
              f"({len(offered)} of {len(TOOLS)} tools, mode {args.http_tools}, "
              f"{'bearer token required' if args.http_token else 'no token'}). "
              f"Events: GET /mcp?session=<id>. Health: /health.", file=sys.stderr)
        if args.both:
            threading.Thread(target=httpd.serve_forever, name="openvchat-http", daemon=True).start()
            try:
                Server("openvchat", __version__, TOOLS, INSTRUCTIONS).serve()
            finally:
                httpd.shutdown()
                httpd.server_close()
        else:
            try:
                httpd.serve_forever()
            except KeyboardInterrupt:
                pass
            finally:
                httpd.server_close()
    finally:
        MANAGER.close_all()


if __name__ == "__main__":
    main()
