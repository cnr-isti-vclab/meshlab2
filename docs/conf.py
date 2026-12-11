# Configuration file for the Sphinx documentation builder.
project = 'MeshLab'
copyright = '2026, MeshLab Developers'
author = 'MeshLab Developers'
import pathlib, re
# The product version is defined once, in the top-level CMakeLists.txt.
_version = re.search(r'set\(MESHLAB2_VERSION "([^"]+)"',
                     (pathlib.Path(__file__).resolve().parent.parent / 'CMakeLists.txt').read_text())
release = _version.group(1) if _version else ''

extensions = ['myst_parser', 'sphinx.ext.mathjax']
myst_enable_extensions = ['dollarmath']

templates_path = ['_templates']
exclude_patterns = ['_build', 'Thumbs.db', '.DS_Store', 'generate_api.py']

html_theme = 'furo'
html_static_path = ['_static']
