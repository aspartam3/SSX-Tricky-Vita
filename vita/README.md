# The PS Vita port

How to build it is in [docs/building-vita.md](../docs/building-vita.md). `build.py` is the one script to run; the other folders are its parts.

Names in the code:

- `sub_0016B070` is a function of the game at that address in its Xbox program. `_b` is its form that takes registers directly, `_o` the original where the port has its own version.
- `T60` and the like in comments are numbers of test builds, to tell which change something belongs to.
- `OT_...` switches come from the project's first name. Those not set in `build.py` are for measuring and testing, and are off in the release.
