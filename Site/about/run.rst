Run the benchmarks
==================

The suite runs on Linux, macOS and Windows with CMake 3.22 or later, a C++23 compiler and Python 3.

.. code-block:: bash

   git clone --recurse-submodules https://github.com/EBGeometry/EBGeometry-benchmarks.git
   cd EBGeometry-benchmarks
   cmake -S . -B build
   cmake --build build --parallel
   python3 bench.py run --quick     # about a minute: checks that everything builds, runs and agrees
   python3 bench.py run             # the full suite

``run`` prints a table per task, with each library's throughput on one thread and on every thread and its
ratio to EBGeometry's default configuration, and writes a results file in ``build/results/``.
``python3 bench.py report <file>`` shows a results file again.

For figures worth comparing, close other programs first: the run records the machine's load, and a busy
machine measures slower and noisier. On Linux, ``--pin-cpu C`` pins the single-thread runs to one CPU (on a
hybrid CPU, a performance core).

The benchmarks always measure a released EBGeometry: the repository pins the latest release.
