How the comparisons work
========================

The comparisons are not a scoreboard. Each library here is excellent work, and the point of measuring EBGeometry
beside them is to know where it stands, fairly, on the queries they share. A comparison is only worth having if
every library in it is used as its authors intend, so the rules below are what each comparison follows.

**The same work for every library.** Each benchmark gives every library the same input (generated from a fixed
random sequence, or read once from a public mesh) and the same queries, in the same order, at the same
precision. Each library builds its own structure, as its documentation describes; converting the input to its
format is part of its build.

**Each library at its best, and at its default.** A library runs in its default configuration and, where its
documentation names a faster one, in that too (fcpw's vectorized BVH, tinybvh's wide BVH layouts, CGAL's
``Simple_cartesian`` kernel). EBGeometry
runs in its default configuration, the **baseline**, and in the one tuned to the host's SIMD width. Every
parameter that selects code is recorded with the results. The maintainers of every library are welcome to
correct how it is configured here.

**The same compiler and flags.** Everything is compiled in one build, with the same compiler and the same
flags, for the machine it runs on. ArborX, which needs Kokkos and C++20, is built in a project of its own within that
build, by the same compilers (see :doc:`../comparisons/kokkos`). CGAL's code is compiled in translation units of its
own, with the flags its CMake configuration adds (``-frounding-math`` with GCC, which its exact predicates need), so
that they do not reach the other libraries. libigl's code is compiled in translation units of its own too, with the
same flags as the others', and with its own Eigen, which never meets the Eigen that fcpw brings.

**Measured on one thread and on every thread.** Each query set runs on one thread, then on every hardware
thread (the same thread harness for every library; ArborX runs on Kokkos's Serial and OpenMP backends instead, so its
results are tasks of their own, each with its own EBGeometry baseline). Each figure is the median of several repetitions, after an
untimed warm-up.

**Answers checked first.** Every library's answers are compared with a reference: a brute-force computation in
double precision on a sample of the queries, and, for rays, another library on every ray. A result is **ok**
when no answer differs, **explained** when the only differences are of accepted kinds (two triangles hit at the
same distance, a ray grazing an edge), and **fail** otherwise. A failed result is shown, and never compared.

Reading a comparison
--------------------

Absolute speeds depend on the machine, so they are not compared across machines. What is compared is a
**ratio**: a library's throughput (queries or rays per second) over EBGeometry's default configuration's, on
the same machine, in the same run, at the same thread count. 2× means twice as fast as EBGeometry; 0.5× half as
fast. The charts draw one dot per machine on a logarithmic scale, so that 2× and 0.5× are as far from 1×, and
mark the median over the machines.

**Precision groups.** Some libraries work in one precision only (fcpw in float, TriangleMeshDistance and CGAL's mesh
kernels in double), and libigl's distances run in double, the precision of its default matrices: EBGeometry runs in
both, and each library is compared with EBGeometry in its own precision. The ray comparison is in float only; CGAL
takes part in it computing in double, from the same float input, and libigl with float matrices (its triangle test in
double).

**GPUs.** On a CPU every library runs on the same cores, through the same compiler and flags, so a ratio measures the
library. On a GPU, libraries are put side by side only when that still holds: the same runtime (CUDA with CUDA, HIP
with HIP), the same device, the same precision and the same compiler, and each result names the GPU, its driver and
the toolkit. Libraries that run through another runtime (OpenCL, Slang) are not compared with them, and a library
that uses hardware the others cannot (ray-tracing cores, through OptiX) would be a category of its own. On a GPU
the build of a tree matters as much as its queries, so every builder a library offers is timed, and the queries
are timed on each library's trees: a reader sees what a quicker build costs in queries, and what a better tree
costs to build. EBGeometry's GPU runs are also measured against its own CPU: the same query, with the same code, on
every thread of the CPU and on the GPU of the same machine.

**What a comparison does not show.** A benchmark measures the one task two libraries share. EBGeometry also
computes things the others do not (a signed distance where the comparison uses the unsigned one, the hit point
and normal of a ray), which its time includes; each comparison page says where.
