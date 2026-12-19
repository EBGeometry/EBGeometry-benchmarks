MeshSDF
=======

The distance from a point to a triangle mesh (the closest point on its surface): EBGeometry's
`TriMeshSDF` against [fcpw](https://github.com/rohan-sawhney/fcpw) and
[TriangleMeshDistance](https://github.com/InteractiveComputerGraphics/TriangleMeshDistance).

The same work for every library:

* One triangle list, read once by EBGeometry's reader; each library builds its own structure from it,
  converting it to its own input format as part of its build.
* Two query sets of 200,000 points each (10,000 with `--quick`), from a fixed random sequence:
  **closest-point-box**, uniform in the mesh's box grown by half its size, and **closest-point-shell**,
  within 1% of the box's diagonal of the surface, where the structures do the most work.
* Queries run on one thread, then on every thread; builds on one thread.

Precision groups: fcpw works in float, with its Enoki CPU vectorization (`FCPW_USE_ENOKI`) at the
instruction set's width (`FCPW_SIMD_WIDTH`: 16 with AVX-512, 8 with AVX2, 4 otherwise, chosen by the CMake
build); TriangleMeshDistance works in double, scalar. EBGeometry runs in both, with its default branching
factor and width (the baseline) and, where it differs, the host's SIMD width. EBGeometry computes a signed
distance, which is what it is for; the others, and the comparison, use the unsigned distance. Every
library's distances are checked against a double-precision brute force over every triangle, on 1,000
queries per set.

The default mesh is the armadillo of `common-3d-test-models` (99,976 triangles); `--mesh FILE` takes
another. Needs the `fcpw`, `TriangleMeshDistance` and `common-3d-test-models` submodules:

```bash
git -C .. submodule update --init Submodules/fcpw Submodules/common-3d-test-models Submodules/TriangleMeshDistance
git -C ../Submodules/fcpw submodule update --init deps/eigen   # Eigen only (skip GPU slang-rhi)
```

It is built with the others from the repository's top level (see the top-level `README.md`) and runs as
`build/bin/MeshSDF` (`--help` for the options).
