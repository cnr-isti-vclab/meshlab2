# LAS Extensions

What is left of [LAS/LAZ Support](../history/las_support.md) after its stages 1 to 3 shipped
(the document origin, 2026-11-28; `io_las` reading and writing LAS 1.0 to 1.4 and LAZ, with its
load options, 2026-11-29): the LAS 1.4 extra bytes, the coordinate system's round trip, the
fields not read, and stage 4, COPC. How LAS works now is in [Data
Model](../data_model.md#named-scalars) (the fields, the point budget, the export version) and
the origin under "Origin" there. Split out on 2026-12-11.

**Status: not implemented; COPC optional.** Extra bytes and the coordinate system both wait on
a place for per-layer format metadata, which the data model does not have.

See also: [Load Options](load_options.md), [Test Data](../test_data.md),
[Integer Labels](integer_labels.md) (the LAS integer fields as categorical scalars).

## 1. Not done in stage 2

- **Extra bytes** (LAS 1.4): neither read nor written, so normals and other named attributes
  do not round-trip through LAS; `NormalX/Y/Z` read as vertex normals belongs here.
- **The coordinate system** is read for its unit only. Keeping the WKT or GeoTIFF keys as layer
  metadata and writing them back needs a place for per-layer format metadata, which the data
  model does not have yet.
- **GPS time** is written back relative to the earliest point, since the offset has nowhere to
  live on the layer either; the load's log has it.
- **Edge of flight line, scanner channel** are not read. (Scan direction is, since
  2026-12-04: *Keep scan direction*.)
- **Intensity vs. scalar**: any scalar is written as intensity, clamped; a scalar that did not
  come from intensity would rather be an extra field.

## 2. COPC (stage 4)

A COPC file stores its points in octree order, and its hierarchy VLR gives the point range of
each node. Reading a level of detail, or the nodes inside a box, is then a seek and a read per
node, through LASzip's seek. That turns the point budget from a stride into a spatially
even subset, and lets a region of a national survey be opened without reading the rest. It is
a few hundred lines of hierarchy parsing, worth doing once stage 2 is in use.

## 3. Validation still wanted

One real airborne tile in the dataset manifest ([Test Data](../test_data.md)), and a file with
RGB stored in 8 bits.
