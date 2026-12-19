Contribute your results
=======================

A full run, from a checkout without changes, whose answers all agree, can be added to this site:

.. code-block:: bash

   python3 bench.py submit build/results/<file>.json        # copies it into results/<suite version>/
   python3 bench.py submit build/results/<file>.json --pr   # and opens the pull request from your fork

Without ``--pr``, open the pull request yourself: from your fork of
`EBGeometry-benchmarks <https://github.com/EBGeometry/EBGeometry-benchmarks>`__, add the file under
``results/``. CI checks it, and once it is merged the site shows your machine.

What is published
-----------------

The results, the description of the machine (CPU, core count, memory, GPU, operating system, compiler and
flags, the libraries' versions) and the conditions of the run (load, frequency governor). If you choose, your
GitHub account names the results: ``submit`` takes it from the GitHub CLI, and ``--github ''`` leaves it out.
Nothing else that names you or your computer is collected: no hostname, username, file paths or serial
numbers. The machine is identified by a hash of its hardware, so that the same kind of machine counts as one.

The results are published under `CC-BY-4.0 <https://creativecommons.org/licenses/by/4.0/>`__: anyone may
reuse them, naming where they come from. To have results removed, open an issue or a pull request that
deletes the file.
