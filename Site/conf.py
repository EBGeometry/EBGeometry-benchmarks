# SPDX-FileCopyrightText: 2026 Robert Marskar <robert.marskar@sintef.no>
#
# SPDX-License-Identifier: GPL-3.0-or-later

# The benchmark site: Sphinx with EBGeometry's theme (Shibuya, the same version and the same stylesheet), so that
# the two sites look alike. The pages that depend on the results (the data file, a page per machine) are
# generated from results/ by generate.py before every build; the charts and tables are drawn in the browser by
# _static/bench.js from that data file.
#
# Build: pip install -r Site/requirements.txt && sphinx-build -W Site Site/_build/html

import os
import sys

sys.dont_write_bytecode = True  # no __pycache__ in the source tree
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import generate  # noqa: E402

project = "EBGeometry benchmarks"
author = ""
copyright = "the EBGeometry contributors"
html_show_copyright = False
html_title = "EBGeometry benchmarks"

exclude_patterns = ["_build", "README.md"]

html_theme = "shibuya"
html_theme_options = {
    "accent_color": "blue",
    "color_mode": "dark",
    "github_url": "https://github.com/EBGeometry/EBGeometry-benchmarks",
    # The bar the three EBGeometry sites share, in the same order on each (Library, Integrations, Benchmarks), with the
    # current site's entry marked in my_theme.css; then this site's own entries.
    "nav_links": [
        {"title": "Library", "url": "https://ebgeometry.github.io/EBGeometry/"},
        {"title": "Integrations", "url": "https://ebgeometry.github.io/EBGeometry-Integrations/"},
        {"title": "Benchmarks", "url": "https://ebgeometry.github.io/EBGeometry-benchmarks/"},
        {"title": "Comparisons", "url": "comparisons/index"},
        {"title": "Machines", "url": "machines/index"},
        {"title": "Contribute", "url": "about/contribute"},
    ],
}
html_static_path = ["_static"]


def generate_pages(app):
    generate.main()


def setup(app):
    app.add_css_file("my_theme.css")
    app.add_css_file("bench.css")
    app.add_js_file("generated/data.js")
    app.add_js_file("bench.js")
    app.connect("builder-inited", generate_pages)
