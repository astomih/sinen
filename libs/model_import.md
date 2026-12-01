# Model importer sources

- [cgltf 1.15](https://github.com/jkuhlmann/cgltf/tree/360db1a95480fe102ae9c69b27c5d101167ff5ba)
- [ufbx 0.19.0](https://github.com/ufbx/ufbx/tree/4585bb19b50aa3cd31d035d05ebe1fceb53e0e50)
- [VRM.h](https://github.com/infosia/VRM.h/tree/fee0450512ef83d7cbbe97937dcbe95325215299)
- [JSON for Modern C++ 3.12.0](https://github.com/nlohmann/json/tree/v3.12.0)

The ufbx implementation is the upstream `ufbx.c` stored as `ufbx.impl.h`.
The local `UFBX_IMPLEMENTATION` guard includes it in a single translation unit.
