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
documentation names a faster one, in that too (fcpw's vectorized BVH, tinybvh's wide BVH layouts). EBGeometry
runs in its default configuration, the **baseline**, and in the one tuned to the host's SIMD width. Every
parameter that selects code is recorded with the results. The maintainers of every library are welcome to
correct how it is configured here.

**The same compiler and flags.** Everything is compiled in one build, with the same compiler and the same
flags, for the machine it runs on.

**Measured on one thread and on every thread.** Each query set runs on one thread, then on every hardware
thread (the same thread harness for every library). Each figure is the median of several repetitions, after an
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

**Precision groups.** Some libraries work in one precision only (fcpw in float, TriangleMeshDistance in
double): EBGeometry runs in both, and each library is compared with EBGeometry in its own precision.

**GPUs.** The libraries are compared on the CPU only. On a CPU every library runs on the same cores, through the same
compiler and flags, so a ratio measures the library. On a GPU each would run through its own runtime and compiler
(CUDA, OpenCL, OptiX, Slang), some on hardware the others cannot use (ray-tracing cores), and a ratio would measure
those as much as the library. So no library is compared with another on a GPU. EBGeometry's GPU runs are measured
against itself instead: the same query, with the same code, on every thread of the CPU and on the GPU of the same
machine.

**What a comparison does not show.** A benchmark measures the one task two libraries share. EBGeometry also
computes things the others do not (a signed distance where the comparison uses the unsigned one, the hit point
and normal of a ray), which its time includes; each comparison page says where.
