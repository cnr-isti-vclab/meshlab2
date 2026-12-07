#include "plugins/io_las/lasplugin.h"

#include "meshioplugin.h"
#include "meshiopluginmanager.h"
#include "meshscalars.h"

#include <wrap/io_trimesh/io_mask.h>
#include <vcg/complex/allocate.h>

#include <QFile>
#include <QFileInfo>
#include <QObject>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <memory>
#include <optional>
#include <vector>

#include <laszip/laszip_api.h>

// ASPRS LAS 1.0-1.4 and its LASzip-compressed form LAZ, read and written through the LASzip
// C API (docs/design/proposals/las_support.md §4, §5).
namespace {

using Mask = vcg::tri::io::Mask;
using Alloc = vcg::tri::Allocator<VCGMesh>;

constexpr int kErrOpen = -1;
constexpr int kErrRead = -2;
constexpr int kErrNoPoints = -3;
constexpr int kErrSaveUnsupportedFormat = -1000;
constexpr int kErrSaveNoPoints = -1001;
constexpr int kErrSaveWriteFailed = -1002;

// The load options (loadParameters).
constexpr auto kMaxPoints = "maxPoints";
constexpr auto kKeepGpsTime = "keepGpsTime";
constexpr int kDefaultMaxPoints = 30'000'000;

// The named vertex attributes the per-point fields become, and come back from on save. A
// field that is zero on every point read is not kept.
constexpr auto kClassification = "classification";
constexpr auto kReturnNumber = "return_number";
constexpr auto kNumberOfReturns = "number_of_returns";
constexpr auto kIntensity = "intensity";        // the current scalar, as read
constexpr auto kScanAngle = "scan_angle";       // float, degrees
constexpr auto kUserData = "user_data";
constexpr auto kPointSourceId = "point_source_id";
constexpr auto kNearInfrared = "near_infrared";
constexpr auto kGpsTime = "gps_time";           // float, seconds after the file's first
// The flag bits, as LAS 1.4 lays them out: 1 synthetic, 2 key-point, 8 overlap. Withheld
// points (4) are not read.
constexpr auto kFlags = "flags";
// The scanner's mirror direction, 0 or 1, which flips at the end of every scanline: with the
// points in file order it marks the scanlines (CGAL's scanline_orient_normals reads it so).
constexpr auto kScanDirection = "scan_direction";

constexpr int kIntFieldCount = 8;
constexpr const char *kIntFields[kIntFieldCount] = { kClassification, kReturnNumber, kNumberOfReturns,
    kUserData, kPointSourceId, kNearInfrared, kFlags, kScanDirection };

// One load option per field, which reads it or leaves it out: on by default, but for GPS time
// (kKeepGpsTime, declared on its own). Every option is declared for every file, whether or not
// its point format has the field, so that a script passing the same options to a batch of
// tiles in different formats is not refused.
struct FieldOption
{
    const char *id;
    const char *label;
    const char *help;
};
constexpr auto kKeepIntensity = "keepIntensity";
constexpr auto kKeepColor = "keepColor";
constexpr auto kKeepClassification = "keepClassification";
constexpr auto kKeepReturns = "keepReturns";
constexpr auto kKeepScanAngle = "keepScanAngle";
constexpr auto kKeepUserData = "keepUserData";
constexpr auto kKeepPointSourceId = "keepPointSourceId";
constexpr auto kKeepNearInfrared = "keepNearInfrared";
constexpr auto kKeepFlags = "keepFlags";
constexpr auto kKeepScanDirection = "keepScanDirection";
constexpr FieldOption kFieldOptions[] = {
    { kKeepIntensity, QT_TR_NOOP("Keep intensity"), QT_TR_NOOP("Each point's intensity, as the vertex scalar.") },
    { kKeepColor, QT_TR_NOOP("Keep color"), QT_TR_NOOP("Each point's RGB, as the vertex color.") },
    { kKeepClassification, QT_TR_NOOP("Keep classification"),
        QT_TR_NOOP("Each point's class (2 ground, 6 building...), as the attribute `classification`.") },
    { kKeepReturns, QT_TR_NOOP("Keep returns"),
        QT_TR_NOOP("Which return of its pulse each point is, and of how many, as the attributes "
                   "`return_number` and `number_of_returns`.") },
    { kKeepScanAngle, QT_TR_NOOP("Keep scan angle"), QT_TR_NOOP("The scan angle, in degrees, as the attribute `scan_angle`.") },
    { kKeepUserData, QT_TR_NOOP("Keep user data"), QT_TR_NOOP("The user data byte, as the attribute `user_data`.") },
    { kKeepPointSourceId, QT_TR_NOOP("Keep point source ID"),
        QT_TR_NOOP("The flight line or scan each point came from, as the attribute `point_source_id`.") },
    { kKeepNearInfrared, QT_TR_NOOP("Keep near-infrared"),
        QT_TR_NOOP("The near-infrared channel (point formats 8 and 10), as the attribute `near_infrared`.") },
    { kKeepFlags, QT_TR_NOOP("Keep flags"),
        QT_TR_NOOP("The synthetic, key-point and overlap bits, as the attribute `flags` (1, 2 and 8).") },
    { kKeepScanDirection, QT_TR_NOOP("Keep scan direction"),
        QT_TR_NOOP("The scan direction flag, 0 or 1, as the attribute `scan_direction`: it flips at the end of every "
                   "scanline, which Orient Point Cloud Normals by Scanlines reads.") },
};
// The option each integer field is read under.
constexpr const char *kIntFieldOption[kIntFieldCount] = { kKeepClassification, kKeepReturns, kKeepReturns,
    kKeepUserData, kKeepPointSourceId, kKeepNearInfrared, kKeepFlags, kKeepScanDirection };

// LAS 1.4's scan angle counts 0.006 degrees.
constexpr double kExtendedScanAngleStep = 0.006;

QString normalizedExtension(const QString &filename)
{
    return QFileInfo(filename).suffix().trimmed().toLower();
}

bool isLasExtension(const QString &ext)
{
    return ext == QLatin1String("las") || ext == QLatin1String("laz");
}

constexpr int kMaskCapability = Mask::IOM_VERTCOORD | Mask::IOM_VERTCOLOR | Mask::IOM_VERTQUALITY;

bool hasGpsTime(int format) { return format == 1 || format >= 3; }
bool hasRgb(int format) { return format == 2 || format == 3 || format == 5 || format == 7 || format == 8 || format == 10; }
bool hasNearInfrared(int format) { return format == 8 || format == 10; }
bool hasWaveform(int format) { return format == 4 || format == 5 || format == 9 || format == 10; }

// A LASzip handle, destroyed (and its file closed) however the function using it returns.
struct LasHandle
{
    laszip_POINTER ptr = nullptr;
    bool reading = false;
    bool writing = false;
    LasHandle() { laszip_create(&ptr); }
    ~LasHandle()
    {
        if (reading)
            laszip_close_reader(ptr);
        if (writing)
            laszip_close_writer(ptr);
        laszip_destroy(ptr);
    }
    QString error() const
    {
        laszip_CHAR *message = nullptr;
        laszip_get_error(ptr, &message);
        return message ? QString::fromLocal8Bit(message) : QString();
    }
};

// The unit of the file's coordinate system: its GeoTIFF ProjLinearUnitsGeoKey (LAS 1.0-1.3)
// or the last UNIT of its WKT (LAS 1.4), which in a projected or compound system is a length.
// Unknown when the file has neither, or its system is geographic.
LengthUnit fileUnit(const laszip_header_struct &header, QStringList &messages)
{
    std::optional<int> epsgUnit;
    for (laszip_U32 i = 0; i < header.number_of_variable_length_records; ++i) {
        const laszip_vlr_struct &vlr = header.vlrs[i];
        if (std::strncmp(vlr.user_id, "LASF_Projection", 16) != 0 || !vlr.data)
            continue;
        if (vlr.record_id == 34735 && vlr.record_length_after_header >= 8) {
            const auto *keys = reinterpret_cast<const laszip_U16 *>(vlr.data);
            const int keyCount = std::min<int>(keys[3], (vlr.record_length_after_header / 8) - 1);
            for (int k = 1; k <= keyCount; ++k)
                if (keys[4 * k] == 3076 && keys[4 * k + 1] == 0)   // ProjLinearUnitsGeoKey, inline value
                    epsgUnit = keys[4 * k + 3];
        } else if (vlr.record_id == 2112) {
            const QString wkt = QString::fromLatin1(reinterpret_cast<const char *>(vlr.data),
                vlr.record_length_after_header).toLower();
            const int unit = wkt.lastIndexOf(QLatin1String("unit["));
            if (unit < 0)
                continue;
            const QString name = wkt.mid(unit, 48);
            if (name.contains(QLatin1String("survey")))
                epsgUnit = 9003;
            else if (name.contains(QLatin1String("foot")) || name.contains(QLatin1String("feet")))
                epsgUnit = 9002;
            else if (name.contains(QLatin1String("metre")) || name.contains(QLatin1String("meter")))
                epsgUnit = 9001;
        }
    }
    if (!epsgUnit)
        return LengthUnit::Unknown;
    switch (*epsgUnit) {
    case 9001: return LengthUnit::Meter;
    case 9002: return LengthUnit::Foot;
    case 9003:
        messages << QObject::tr("The file's coordinates are in US survey feet, taken as feet "
                                "(they differ by 2 parts in a million).");
        return LengthUnit::Foot;
    default: return LengthUnit::Unknown;
    }
}

// How many point records the file holds. laszip_get_point_count counts those read so far.
qint64 pointRecordCount(const laszip_header_struct &header)
{
    return header.extended_number_of_point_records > 0 ? qint64(header.extended_number_of_point_records)
                                                       : qint64(header.number_of_point_records);
}

class LasPlugin final : public MeshIOPlugin
{
public:
    QString pluginId() const override { return QStringLiteral("io_las"); }
    QString name() const override { return QObject::tr("LAS/LAZ Point Cloud Import/Export"); }
    QStringList supportedExtensions() const override { return { QStringLiteral("las"), QStringLiteral("laz") }; }
    bool canLoad(const QString &filename) const override { return isLasExtension(normalizedExtension(filename)); }
    bool canSave(const QString &filename) const override { return canLoad(filename); }
    MeshIOCapabilities loadCapabilities(const QString &) const override { return { kMaskCapability, false, false }; }
    bool isGeoreferenced(const QString &) const override { return true; }
    QString filterString() const override { return QObject::tr("LAS Point Clouds (*.las *.laz)"); }
    QString saveFilterString() const override { return QObject::tr("LAS Point Cloud (*.las *.laz)"); }
    int saveMaskCapability(const QString &filename) const override
    {
        return canSave(filename) ? kMaskCapability : 0;
    }

    std::vector<MeshFilterParameterDescriptor> loadParameters(const QString &) const override
    {
        MeshFilterParameterDescriptor maxPoints;
        maxPoints.id = QString::fromLatin1(kMaxPoints);
        maxPoints.label = QObject::tr("Point budget");
        maxPoints.helpMarkdown = QObject::tr(
            "The most points to read. An airborne tile often holds 10 to 100 million points, "
            "about 40 bytes each in memory; a file with more than this is read with an even "
            "stride (every second point, every third...), which keeps the scan pattern, and the "
            "log says how many were skipped. 0 reads every point.");
        maxPoints.type = MeshFilterParameterType::Int;
        maxPoints.defaultValue = kDefaultMaxPoints;
        maxPoints.minValue = 0;
        maxPoints.maxValue = std::numeric_limits<int>::max();
        std::vector<MeshFilterParameterDescriptor> parameters { maxPoints };

        for (const FieldOption &field : kFieldOptions) {
            MeshFilterParameterDescriptor keep;
            keep.id = QString::fromLatin1(field.id);
            keep.label = QObject::tr(field.label);
            keep.helpMarkdown = QObject::tr(field.help) + QLatin1Char(' ')
                + QObject::tr("Off leaves it out: a named attribute costs 4 bytes a point, 400 MB on "
                              "100 million. A file whose point format has no such field gives nothing either way.");
            keep.type = MeshFilterParameterType::Bool;
            keep.defaultValue = true;
            parameters.push_back(keep);
        }

        MeshFilterParameterDescriptor gps;
        gps.id = QString::fromLatin1(kKeepGpsTime);
        gps.label = QObject::tr("Keep GPS time");
        gps.helpMarkdown = QObject::tr(
            "Whether each point's GPS time becomes the vertex attribute `gps_time`, in seconds "
            "after the file's earliest point: a float holds an absolute GPS time only to about a "
            "minute. The earliest time goes to the log. Saving writes the attribute back as it "
            "is, relative to that time.");
        gps.type = MeshFilterParameterType::Bool;
        gps.defaultValue = false;
        parameters.push_back(gps);
        return parameters;
    }

    int load(const QString &filename, VCGMesh &mesh, vcg::CallBackPos *cb, int *outLoadMask) const override
    {
        MeshIOLoadContext context;
        return load(filename, mesh, cb, outLoadMask, nullptr, context);
    }

    // Every point record not marked withheld, up to the point budget, placed relative to the
    // document origin in double precision (GeoreferencedPlacement). Intensity becomes the
    // vertex scalar; RGB the vertex color, read as 8-bit values when no channel of any point
    // read exceeds 255, as some writers store them, and as 16-bit otherwise; the other fields
    // named attributes. Each field is read only when its load option (kFieldOptions) asks.
    int load(const QString &filename, VCGMesh &mesh, vcg::CallBackPos *cb, int *outLoadMask,
        MeshIOMaterialSet *outMaterialSet, MeshIOLoadContext &context) const override
    {
        if (outMaterialSet)
            outMaterialSet->clear();
        LasHandle las;
        laszip_BOOL compressed = 0;
        if (!las.ptr || laszip_open_reader(las.ptr, QFile::encodeName(filename).constData(), &compressed) != 0) {
            context.messages << las.error();
            return kErrOpen;
        }
        las.reading = true;
        laszip_header_struct *header = nullptr;
        laszip_point_struct *point = nullptr;
        if (laszip_get_header_pointer(las.ptr, &header) != 0 || laszip_get_point_pointer(las.ptr, &point) != 0)
            return kErrRead;
        const qint64 count = pointRecordCount(*header);
        if (count <= 0)
            return kErrNoPoints;

        const int format = header->point_data_format & 0x3f;
        const bool extended = format >= 6;
        auto keep = [&](const char *option, bool byDefault = true) {
            return context.options.value(QString::fromLatin1(option), byDefault).toBool();
        };
        const bool intensity = keep(kKeepIntensity);
        const bool rgb = hasRgb(format) && keep(kKeepColor);
        const bool keepGps = hasGpsTime(format) && keep(kKeepGpsTime, false);
        const bool keepScanAngle = keep(kKeepScanAngle);
        std::array<bool, kIntFieldCount> intKept;
        for (int f = 0; f < kIntFieldCount; ++f)
            intKept[f] = keep(kIntFieldOption[f]);
        const qint64 budget = context.options.value(QString::fromLatin1(kMaxPoints), kDefaultMaxPoints).toLongLong();
        const qint64 stride = budget > 0 ? (count + budget - 1) / budget : 1;
        const qint64 capacity = (count + stride - 1) / stride;

        mesh.Clear();
        Alloc::AddVertices(mesh, size_t(capacity));
        std::array<VCGMesh::PerVertexAttributeHandle<int>, kIntFieldCount> ints;
        for (int f = 0; f < kIntFieldCount; ++f)
            if (intKept[f])
                ints[f] = Alloc::GetPerVertexAttribute<int>(mesh, kIntFields[f]);
        VCGMesh::PerVertexAttributeHandle<float> scanAngle;
        if (keepScanAngle)
            scanAngle = Alloc::GetPerVertexAttribute<float>(mesh, kScanAngle);
        VCGMesh::PerVertexAttributeHandle<float> gpsTime;
        if (keepGps)
            gpsTime = Alloc::GetPerVertexAttribute<float>(mesh, kGpsTime);
        std::array<bool, kIntFieldCount> intUsed {};
        bool scanAngleUsed = false;
        std::vector<double> gps;                         // absolute, offset once all are read
        std::vector<std::array<laszip_U16, 3>> colors;   // scaled once the largest is known
        if (keepGps)
            gps.reserve(size_t(capacity));
        if (rgb)
            colors.reserve(size_t(capacity));
        laszip_U16 largestColor = 0;

        GeoreferencedPlacement placement(context.origin);
        size_t kept = 0;
        qint64 withheld = 0;
        for (qint64 i = 0; i < count; ++i) {
            if (laszip_read_point(las.ptr) != 0) {
                context.messages << QObject::tr("Reading stopped at point %1 of %2: %3")
                                        .arg(i).arg(count).arg(las.error());
                break;
            }
            if (cb && (i & 0xfffff) == 0)
                cb(int(i * 100 / count), "Loading LAS points\r");
            if (i % stride != 0)
                continue;
            const bool isWithheld = point->withheld_flag || (extended && (point->extended_classification_flags & 4));
            if (isWithheld) {
                ++withheld;
                continue;
            }
            VCGVertex &v = mesh.vert[kept];
            v.P() = placement.place(vcg::Point3d(point->X * header->x_scale_factor + header->x_offset,
                point->Y * header->y_scale_factor + header->y_offset,
                point->Z * header->z_scale_factor + header->z_offset));
            v.Q() = intensity ? float(point->intensity) : 0.0f;
            v.C() = vcg::Color4b::White;
            v.N() = vcg::Point3f(0, 0, 0);
            const int values[kIntFieldCount] = {
                extended ? int(point->extended_classification) : int(point->classification),
                extended ? int(point->extended_return_number) : int(point->return_number),
                extended ? int(point->extended_number_of_returns) : int(point->number_of_returns),
                int(point->user_data),
                int(point->point_source_ID),
                hasNearInfrared(format) ? int(point->rgb[3]) : 0,
                extended ? int(point->extended_classification_flags & 0xb)
                         : int(point->synthetic_flag) | int(point->keypoint_flag) << 1,
                int(point->scan_direction_flag),
            };
            for (int f = 0; f < kIntFieldCount; ++f) {
                if (!intKept[f])
                    continue;
                ints[f][kept] = values[f];
                intUsed[f] = intUsed[f] || values[f] != 0;
            }
            if (keepScanAngle) {
                const float angle = extended ? float(point->extended_scan_angle * kExtendedScanAngleStep)
                                             : float(point->scan_angle_rank);
                scanAngle[kept] = angle;
                scanAngleUsed = scanAngleUsed || angle != 0;
            }
            if (keepGps)
                gps.push_back(point->gps_time);
            if (rgb) {
                colors.push_back({ point->rgb[0], point->rgb[1], point->rgb[2] });
                largestColor = std::max({ largestColor, point->rgb[0], point->rgb[1], point->rgb[2] });
            }
            ++kept;
        }

        // Withheld points, and a file that ended early, leave slots unused.
        for (size_t i = kept; i < mesh.vert.size(); ++i)
            Alloc::DeleteVertex(mesh, mesh.vert[i]);
        Alloc::CompactVertexVector(mesh);
        if (kept == 0)
            return kErrNoPoints;
        placement.finish(mesh, context.origin);

        int loadMask = Mask::IOM_VERTCOORD | (intensity ? Mask::IOM_VERTQUALITY : 0);
        if (rgb) {
            loadMask |= Mask::IOM_VERTCOLOR;
            const int shift = largestColor > 255 ? 8 : 0;
            for (size_t i = 0; i < kept; ++i)
                mesh.vert[i].C() = vcg::Color4b(colors[i][0] >> shift, colors[i][1] >> shift, colors[i][2] >> shift, 255);
            if (shift == 0)
                context.messages << QObject::tr("The colors are stored as 8-bit values in the 16-bit fields.");
        }
        for (int f = 0; f < kIntFieldCount; ++f)
            if (intKept[f] && !intUsed[f])
                Alloc::DeletePerVertexAttribute(mesh, kIntFields[f]);
        if (keepScanAngle && !scanAngleUsed)
            Alloc::DeletePerVertexAttribute(mesh, kScanAngle);
        if (keepGps) {
            const double first = *std::min_element(gps.begin(), gps.end());
            for (size_t i = 0; i < kept; ++i)
                gpsTime[i] = float(gps[i] - first);
            context.messages << QObject::tr("GPS time is kept as gps_time, in seconds after %1.")
                                    .arg(first, 0, 'f', 6);
        } else if (hasGpsTime(format)) {
            context.messages << QObject::tr("GPS time is not kept (the Keep GPS time load option).");
        }

        if (stride > 1)
            context.messages << QObject::tr("The point budget of %1 points read one point in %2: %3 of %4 "
                                            "(Reload with Options... reads them all).")
                                    .arg(budget).arg(stride).arg(kept + withheld).arg(count);
        if (withheld > 0)
            context.messages << QObject::tr("%1 points marked withheld were not read.").arg(withheld);
        if (hasWaveform(format))
            context.messages << QObject::tr("The file's waveform packets were not read.");
        context.unit = fileUnit(*header, context.messages);
        if (intensity)
            context.currentScalarNames[size_t(MeshScalars::Element::Vertex)] = QString::fromLatin1(kIntensity);
        if (outLoadMask)
            *outLoadMask = loadMask;
        return 0;
    }

    // LAS 1.2, point format 0 to 3, unless a value needs 1.4 (format 6 to 8): a classification
    // above 31, more than 7 returns, a scan angle beyond +-90 degrees, near-infrared, or more
    // than 4 billion points. Coordinates are true ones (the document origin added back, in
    // double) at 0.001 file units, offset by the origin or, without one, by the points' lowest
    // corner; the scalar called intensity (else the current one) is written as intensity,
    // clamped to 0..65535; color is scaled to 16 bits; the named attributes and scalars load()
    // makes are written back to their fields.
    int save(const QString &filename, VCGMesh &mesh, const MeshIOSaveOptions &options,
        vcg::CallBackPos *cb) const override
    {
        if (!canSave(filename))
            return kErrSaveUnsupportedFormat;
        const int mask = (options.mask != 0 ? options.mask : kMaskCapability) & kMaskCapability;
        const bool writeColor = mask & Mask::IOM_VERTCOLOR;
        const bool writeIntensity = mask & Mask::IOM_VERTQUALITY;

        auto findInt = [&](const char *name) { return Alloc::FindPerVertexAttribute<int>(mesh, name); };
        std::array<VCGMesh::PerVertexAttributeHandle<int>, kIntFieldCount> ints;
        for (int f = 0; f < kIntFieldCount; ++f)
            ints[f] = findInt(kIntFields[f]);
        auto intValue = [&](int f, const VCGVertex &v) {
            return Alloc::IsValidHandle(mesh, ints[f]) ? ints[f][v] : 0;
        };
        // The scalars written to fields of their own, found by name wherever the layer keeps
        // them: in Q() when current -- which the mask may leave out, as every format does -- or
        // in a stored scalar, always written. Intensity, without a scalar of that name, is the
        // current one, unless that is written in a field of its own.
        const QString current = writeIntensity ? options.currentScalarNames[size_t(MeshScalars::Element::Vertex)] : QString();
        MeshScalars::VertexField scanAngle = MeshScalars::vertexField(mesh, current, kScanAngle);
        MeshScalars::VertexField gpsTime = MeshScalars::vertexField(mesh, current, kGpsTime);
        MeshScalars::VertexField intensity = MeshScalars::vertexField(mesh, current, kIntensity);
        if (!intensity.present && !current.isEmpty() && current != QLatin1String(kScanAngle)
            && current != QLatin1String(kGpsTime))
            intensity.present = intensity.current = true;
        const bool hasScanAngle = scanAngle.present;
        const bool hasGps = gpsTime.present;
        const bool hasNir = Alloc::IsValidHandle(mesh, ints[5]);

        vcg::Box3d bounds;
        qint64 pointCount = 0;
        bool needs14 = hasNir;
        for (const auto &v : mesh.vert) {
            if (v.IsD())
                continue;
            bounds.Add(vcg::Point3d::Construct(v.cP()) + options.origin);
            ++pointCount;
            needs14 = needs14 || intValue(0, v) > 31 || intValue(1, v) > 7 || intValue(2, v) > 7
                || (hasScanAngle && std::abs(scanAngle(v)) > 90.5f);
        }
        if (pointCount == 0)
            return kErrSaveNoPoints;
        needs14 = needs14 || pointCount > qint64(std::numeric_limits<laszip_U32>::max());

        LasHandle las;
        laszip_header_struct *header = nullptr;
        laszip_point_struct *point = nullptr;
        if (!las.ptr || laszip_get_header_pointer(las.ptr, &header) != 0
            || laszip_get_point_pointer(las.ptr, &point) != 0)
            return kErrSaveWriteFailed;

        const int format = needs14 ? (hasNir ? 8 : writeColor ? 7 : 6)
                                   : (writeColor ? 2 : 0) + (hasGps ? 1 : 0);
        static constexpr int kRecordLength[] = { 20, 28, 26, 34, 0, 0, 30, 36, 38 };
        header->version_major = 1;
        header->version_minor = needs14 ? 4 : 2;
        header->header_size = needs14 ? 375 : 227;
        header->offset_to_point_data = header->header_size;
        header->point_data_format = laszip_U8(format);
        header->point_data_record_length = laszip_U16(kRecordLength[format]);
        std::strncpy(header->generating_software, "MeshLab", sizeof(header->generating_software) - 1);
        std::strncpy(header->system_identifier, "MeshLab", sizeof(header->system_identifier) - 1);

        const vcg::Point3d offset = options.origin != vcg::Point3d(0, 0, 0)
            ? options.origin
            : vcg::Point3d(std::floor(bounds.min[0]), std::floor(bounds.min[1]), std::floor(bounds.min[2]));
        // A millimeter in meters, coarser if the extent would overflow the 32-bit integers.
        double scale = 0.001;
        const double reach = std::max((bounds.max - offset).Norm(), (bounds.min - offset).Norm());
        while (reach / scale > 2.0e9)
            scale *= 10;
        header->x_scale_factor = header->y_scale_factor = header->z_scale_factor = scale;
        header->x_offset = offset[0];
        header->y_offset = offset[1];
        header->z_offset = offset[2];

        if (laszip_open_writer(las.ptr, QFile::encodeName(filename).constData(),
                normalizedExtension(filename) == QLatin1String("laz")) != 0)
            return kErrSaveWriteFailed;
        las.writing = true;

        qint64 written = 0;
        for (const auto &v : mesh.vert) {
            if (v.IsD())
                continue;
            std::memset(point, 0, offsetof(laszip_point_struct, num_extra_bytes));
            const vcg::Point3d p = vcg::Point3d::Construct(v.cP()) + options.origin;
            point->X = laszip_I32(std::lround((p[0] - offset[0]) / scale));
            point->Y = laszip_I32(std::lround((p[1] - offset[1]) / scale));
            point->Z = laszip_I32(std::lround((p[2] - offset[2]) / scale));
            if (intensity.present)
                point->intensity = laszip_U16(std::clamp(std::lround(intensity(v)), 0L, 65535L));
            const int classification = intValue(0, v), returnNumber = intValue(1, v), returns = intValue(2, v);
            const int flags = intValue(6, v);
            const double angle = hasScanAngle ? scanAngle(v) : 0.0;
            // In 1.4, LASzip wants the legacy classification 0 or the extended one.
            point->classification = laszip_U8(classification >= 0 && classification <= 31 ? classification : 0);
            point->return_number = laszip_U8(std::clamp(returnNumber, 0, 7));
            point->number_of_returns = laszip_U8(std::clamp(returns, 0, 7));
            point->synthetic_flag = flags & 1;
            point->keypoint_flag = (flags >> 1) & 1;
            point->scan_direction_flag = intValue(7, v) != 0;
            point->scan_angle_rank = laszip_I8(std::clamp(std::lround(angle), -90L, 90L));
            point->user_data = laszip_U8(std::clamp(intValue(3, v), 0, 255));
            point->point_source_ID = laszip_U16(std::clamp(intValue(4, v), 0, 65535));
            if (needs14) {
                point->extended_point_type = 1;
                point->extended_classification = laszip_U8(std::clamp(classification, 0, 255));
                point->extended_return_number = laszip_U8(std::clamp(returnNumber, 0, 15));
                point->extended_number_of_returns = laszip_U8(std::clamp(returns, 0, 15));
                point->extended_classification_flags = laszip_U8(flags & 0xb);
                point->extended_scan_angle = laszip_I16(std::clamp(std::lround(angle / kExtendedScanAngleStep), -30000L, 30000L));
            }
            if (hasGps)
                point->gps_time = gpsTime(v);
            if (writeColor) {
                point->rgb[0] = laszip_U16(v.cC()[0] * 257);
                point->rgb[1] = laszip_U16(v.cC()[1] * 257);
                point->rgb[2] = laszip_U16(v.cC()[2] * 257);
            }
            if (hasNir)
                point->rgb[3] = laszip_U16(std::clamp(intValue(5, v), 0, 65535));
            if (laszip_write_point(las.ptr) != 0 || laszip_update_inventory(las.ptr) != 0)
                return kErrSaveWriteFailed;
            if (cb && (++written & 0xfffff) == 0)
                cb(int(written * 100 / pointCount), "Saving LAS points\r");
        }
        las.writing = false;
        return laszip_close_writer(las.ptr) == 0 ? 0 : kErrSaveWriteFailed;
    }

    QString errorString(int errCode) const override
    {
        switch (errCode) {
        case kErrOpen: return QObject::tr("Cannot open the LAS file.");
        case kErrRead: return QObject::tr("Cannot read the LAS file's header.");
        case kErrNoPoints: return QObject::tr("The LAS file holds no points.");
        case kErrSaveUnsupportedFormat: return QObject::tr("Unsupported LAS export format.");
        case kErrSaveNoPoints: return QObject::tr("Cannot save LAS: the layer has no points.");
        case kErrSaveWriteFailed: return QObject::tr("Failed to write the LAS file.");
        default: return QObject::tr("Unknown LAS I/O error.");
        }
    }
};

} // namespace

void registerLasPlugin(MeshIOPluginManager &pluginManager)
{
    pluginManager.registerPlugin(std::make_unique<LasPlugin>());
}
