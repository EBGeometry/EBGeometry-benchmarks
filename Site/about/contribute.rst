Contribute
==========

Results
-------

A full run, from a checkout without changes, whose answers all agree, can be added to this site:

.. code-block:: bash

   python3 bench.py submit build/results/<file>.json        # copies it into results/<suite version>/
   python3 bench.py submit build/results/<file>.json --pr   # and opens the pull request from your fork

Without ``--pr``, open the pull request yourself: from your fork of
`EBGeometry-benchmarks <https://github.com/EBGeometry/EBGeometry-benchmarks>`__, add the file under
``results/``. CI checks it, and once it is merged the site shows your machine.

What is published
^^^^^^^^^^^^^^^^^

The results, the description of the machine (CPU, core count, memory, GPU, operating system, compiler and
flags, the libraries' versions) and the conditions of the run (load, frequency governor). If you choose, your
GitHub account names the results: ``submit`` takes it from the GitHub CLI, and ``--github ''`` leaves it out.
Nothing else that names you or your computer is collected: no hostname, username, file paths or serial
numbers. The machine is identified by a hash of its hardware, so that the same kind of machine counts as one.

The results are published under `CC-BY-4.0 <https://creativecommons.org/licenses/by/4.0/>`__: anyone may
reuse them, naming where they come from. To have results removed, open an issue or a pull request that
deletes the file.

A benchmark
-----------

New benchmarks are welcome: another query, another kind of input, or another library on a task already here. A
benchmark belongs here when it compares libraries on a task they share, fairly (the rules in :doc:`comparisons`),
and when every contributor can run it: its libraries can be redistributed, and its inputs are generated from a
fixed seed or are public files.

#. **Open an issue** in `EBGeometry-benchmarks <https://github.com/EBGeometry/EBGeometry-benchmarks/issues>`__ with
   the task, the libraries (with their licenses), the inputs, the reference the answers are checked against, and
   each library's default and best configuration. Agreeing on the comparison comes first.
#. **Build it** from the nearest existing benchmark: a folder with its program and README, the shared harness for
   the options, the timing, the threads and the results, the library as a submodule, and a page on this site.
   ``CONTRIBUTING.md`` in the repository lists every step.
#. **Open a pull request** from your fork once ``python3 bench.py run --quick`` passes with every answer agreeing,
   and tell the library's maintainers, so that they can check how their library is used and described.
