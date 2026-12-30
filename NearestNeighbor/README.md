NearestNeighbor
===============

For every point of a cloud, its 1 and 8 nearest *other* points: EBGeometry's `PointCloudBVH` and
`PointCloudHashGrid` against [nanoflann](https://github.com/jlblancoc/nanoflann),
[picoflann](https://github.com/rmsalinas/picoflann) and [kd3](https://github.com/KaruroChori/kd3) (a
header-only SoA/SIMD k-d tree; needs C++23), in float and in double.

Inputs, 500,000 points each (50,000 with `--quick`), drawn from a fixed random sequence:

* **uniform-cube**: uniform in the unit cube; the points fill a volume evenly.
* **sphere-surface**: uniform on the unit sphere; locally dense and globally hollow, the harder case for a
  uniform grid, whose cells are then mostly empty.

The same work for every library:

* One query per point, in the same order for all: along a Hilbert curve, so that consecutive queries are
  near each other (the order EBGeometry's own batch query uses). Computing the order is not timed.
* Each query asks for the k nearest other points; a library that cannot leave the query point out asks
  for k + 1 and drops it.
* Queries run on one thread, then on every thread; builds run on one thread (kd3 is compiled without
  OpenMP; building its input array is part of its build).
* EBGeometry's batch query, `allNearestNeighbors()`, on one thread, is a configuration of its own.

The baseline is `PointCloudBVH` with its default branching factor and width (4 and 4). Every library's
squared distances are checked against a double-precision brute force on 500 points per input.

Needs the `nanoflann`, `picoflann` and `kd3` submodules:

```bash
git -C .. submodule update --init Submodules/picoflann Submodules/nanoflann Submodules/kd3
```

It is built with the others from the repository's top level (see the top-level `README.md`) and runs as
`build/bin/NearestNeighbor` (`--help` for the options).

With `-DBENCHMARKS_CGAL=ON` (see the top-level `README.md`; it needs `Submodules/cgal`), [CGAL](https://www.cgal.org)'s
`Orthogonal_k_neighbor_search` joins both precision groups, in `CGALSide.cpp`, the only translation unit that includes
it (a query is one call into it): a `Kd_tree` of the points' indices (`Search_traits_adapter` over
`Search_traits_3<Simple_cartesian<T>>`, the kernel of the package's examples), with its default splitter
(`Sliding_midpoint`, buckets of 10 points). Its build converts the points to CGAL's and builds the tree, which CGAL
would otherwise build at the first query. Each query asks for k + 1 neighbors and drops the query point.
