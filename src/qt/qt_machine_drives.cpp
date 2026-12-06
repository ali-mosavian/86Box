/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The descriptors of each kind of drive the device strip shows,
 *          over the emulator's drives. Which drives a machine has follows
 *          the widget status bar; mounting follows its media menu.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_machine_drives.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTextStream>

#include <cstring>

#ifdef Q_OS_WINDOWS
#    include <windows.h>
#endif

extern "C" {
#include <86box/86box.h>
#include <86box/ini.h>
#include <86box/config.h>
#include <86box/device.h>
#include <86box/timer.h>
#include <86box/cartridge.h>
#include <86box/cassette.h>
#include <86box/cdrom.h>
#include <86box/cdrom_interface.h>
#include <86box/fdd.h>
#include <86box/fdd_86f.h>
#include <86box/fat_image.h>
#include <86box/lpt.h>
#include <86box/hdc.h>
#include <86box/scsi.h>
#include <86box/scsi_device.h>
#include <86box/rdisk.h>
#include <86box/mo.h>
#include <86box/scsi_tape.h>
#include <86box/md.h>
#include <86box/machine.h>
#include <86box/pcmcia.h>
#include <86box/plat.h>
#include <86box/plat_floppy_ioctl.h>
#include <86box/runctl.h>
#include <86box/sound.h>
#include <86box/indicator.h>

extern volatile int fdcinited;
}

namespace {

struct Words {
    Q_DECLARE_TR_FUNCTIONS(DriveKind)
};

const QString WriteProtected = QStringLiteral("wp://");

QString
fromC(const char *text)
{
    return QString::fromUtf8(text);
}

/* Where each bus's drives can be reached, as the widget status bar has it */
bool
hasIDE()
{
    return (machine_has_flags(machine, MACHINE_IDE_QUAD) > 0) || other_ide_present;
}

bool
ideReachable()
{
    const QString hdc = fromC(hdc_get_internal_name(hdc_current[0]));
    return hasIDE() || hdc.startsWith(QStringLiteral("ide")) || hdc.startsWith(QStringLiteral("xtide"))
        || hdc.startsWith(QStringLiteral("mcide"));
}

bool
hasAnySCSI()
{
    if ((machine_has_flags(machine, MACHINE_SCSI) > 0) || other_scsi_present)
        return true;
    for (int i = 0; i < SCSI_CARD_MAX; i++) {
        if (scsi_card_current[i] != 0)
            return true;
    }
    if (pcmcia_enabled) {
        for (int s = 0; s < PCMCIA_SOCKETS; s++) {
            if (pcmcia_card_is_scsi(pcmcia_card_type[s]))
                return true;
        }
    }
    return false;
}

/* The drives of a kind whose bus the machine has */
template <typename Reachable>
QList<int>
drivesWhere(int count, Reachable reachable)
{
    QList<int> found;
    for (int i = 0; i < count; i++) {
        if (reachable(i))
            found.append(i);
    }
    return found;
}

QString
numbered(const QString &name, int drive, int count)
{
    return (count > 1) ? QStringLiteral("%1 %2").arg(name).arg(drive + 1) : name;
}

/* A drive's history in the configuration's slots; relative names are in
   the machine's folder */
MediaHistory
historyIn(char **kept)
{
    return MediaHistory(
        MAX_PREV_IMAGES,
        [kept](int i) {
            QString       image          = kept[i] ? fromC(kept[i]) : QString();
            const bool    protectedImage = image.startsWith(WriteProtected);
            const QString file           = MediaHistory::fileOf(image);
            if (!file.isEmpty() && !file.startsWith(QStringLiteral("ioctl://")) && QFileInfo(file).isRelative())
                image = (protectedImage ? WriteProtected : QString()) + machineFile(file);
            return image;
        },
        [kept](int i, const QString &image) {
            if (!kept[i])
                return;
            strncpy(kept[i], image.toUtf8().constData(), MAX_IMAGE_PATH_LEN - 1);
            kept[i][MAX_IMAGE_PATH_LEN - 1] = '\0';
        });
}

} // namespace

namespace driveparts {

QString
folderProblem(int result, int leftOut)
{
    if (result == FAT_IMAGE_FULL)
        return Words::tr("The folder's files do not fit on this disk.");
    if (result != FAT_IMAGE_OK)
        return Words::tr("The folder could not be made into a disk.");
    if (leftOut)
        return Words::tr("Some of the folder's files did not fit on the disk and were left out.");
    return {};
}

/* The file with the suffix the file type wants */
QString
suffixed(const QString &file, const QString &suffix, const QStringList &alsoFine)
{
    const QFileInfo info(file);
    const QString   own = info.suffix().toLower();
    if (own == suffix || alsoFine.contains(own))
        return file;
    if (!own.isEmpty() && (own == QStringLiteral("86f") || own == QStringLiteral("img") || own == QStringLiteral("zdi") || own == QStringLiteral("mdi")))
        return file.left(file.size() - own.size()) + suffix;
    return file + QLatin1Char('.') + suffix;
}

QVariantMap
option(const QString &text, const QVariant &value)
{
    return {
        { QStringLiteral("text"),  text  },
        { QStringLiteral("value"), value }
    };
}

QVariantMap
field(const QString &id, const QString &kind, const QString &label, const QVariant &value, const QVariantMap &more)
{
    QVariantMap result = more;
    result.insert(QStringLiteral("id"), id);
    result.insert(QStringLiteral("kind"), kind);
    result.insert(QStringLiteral("label"), label);
    result.insert(QStringLiteral("value"), value);
    return result;
}

QVariantMap
nameField(const QString &name)
{
    return field(QStringLiteral("name"), QStringLiteral("name"), Words::tr("Name"), name,
                 {
                     { QStringLiteral("help"), Words::tr("Saved in the machine's folder.") }
    });
}

QVariantMap
form(const QString &title, const QString &text, const QVariantList &fields, const QString &action)
{
    QVariantMap result {
        { QStringLiteral("title"),  title  },
        { QStringLiteral("text"),   text   },
        { QStringLiteral("fields"), fields }
    };
    if (!action.isEmpty())
        result.insert(QStringLiteral("action"), action);
    return result;
}

QStringList
patterns(std::initializer_list<const char *> suffixes)
{
    QStringList result;
    for (const char *suffix : suffixes)
        result.append(QStringLiteral("*.") + QLatin1String(suffix));
    return result;
}

QStringList
filters(const QString &name, const QStringList &accepts)
{
    return { QStringLiteral("%1 (%2)").arg(name, accepts.join(QLatin1Char(' '))) };
}

QStringList
filtersWithArchives(const QString &name, const QStringList &accepts)
{
    return filters(name, accepts) + filters(Words::tr("Archives"), archivePatterns());
}

} // namespace driveparts

namespace {

using namespace driveparts;

QVariantMap
fileTypeField(const QString &headerText, const QString &headerSuffix)
{
    return field(QStringLiteral("type"), QStringLiteral("segmented"), Words::tr("File type"), QStringLiteral("img"),
                 {
                     { QStringLiteral("options"),
                      QVariantList { option(Words::tr("Plain image"), QStringLiteral("img")), option(headerText, headerSuffix) } }
    });
}

/* Every medium of a kind's table, the ones the drive type takes first, as
   the old dialog could make any; the drive's own default is picked */
template <typename DriveType, typename MediumType>
QVariantMap
mediumField(const DriveType *drives, int driveCount, int drive, const MediumType *media, int mediumCount)
{
    const bool   known = (drive >= 0) && (drive < driveCount);
    QVariantList own;
    QVariantList others;
    for (int m = 0; m < mediumCount; m++) {
        QVariantList &list = (!known || drives[drive].supported_media[m]) ? own : others;
        list.append(option(QCoreApplication::translate("NewFloppyDialog", media[m].name), m));
    }
    const int first = known ? drives[drive].default_media : own.value(0).toMap().value(QStringLiteral("value")).toInt();
    return field(QStringLiteral("size"), QStringLiteral("pick"), Words::tr("Size"), first,
                 {
                     { QStringLiteral("options"), own + others                                                                      },
                     { QStringLiteral("help"),    others.isEmpty() ? QString() : Words::tr("The ones this drive takes come first.") }
    });
}

/* Puts an image into one of the SCSI-style drives (removable, MO, MD,
   tape): wp:// makes it write-protected, a folder is made into a disk */
template <typename T>
struct Same {
    using type = T;
};

template <typename Device, typename Drive, typename Close, typename Load, typename Insert>
QString
mountScsiStyle(Drive &drive, Device *dev, bool wasEmpty, const QString &image, Close close, Load load,
               const std::function<int(typename Same<Device>::type *, char *, int *)> &folder, Insert insert)
{
    const QByteArray source   = MediaHistory::fileOf(image).toUtf8();
    const bool       isFolder = folder && !source.isEmpty() && fat_image_is_source(source.constData());
    int              result   = FAT_IMAGE_OK;
    int              leftOut  = 0;

    /* A drive without its device is left alone */
    if (!dev)
        return QString();
    withMachineHeld([&] {
        close(dev);
        drive.read_only = image.startsWith(WriteProtected) ? 1 : 0;
        if (image.isEmpty())
            return;
        QByteArray bytes = image.toUtf8();
        if (isFolder)
            result = folder(dev, bytes.data(), &leftOut);
        else
            load(dev, bytes.data());
        /* Tells the machine the medium changed; from empty, straight to UNIT ATTENTION */
        insert(dev);
        if (wasEmpty)
            insert(dev);
    });
    return folderProblem(result, leftOut);
}

/* Takes the image out of a SCSI-style drive and tells the machine the
   medium went; a drive without its device is left alone */
template <typename Device, typename Drive, typename Close, typename Insert>
void
ejectScsiStyle(Drive &drive, Device *dev, Close close, Insert insert)
{
    if (!dev)
        return;
    close(dev);
    drive.image_path[0] = 0;
    if (drive.bus_type)
        insert(dev);
}

/* Host drives of this computer that hold CDs */
QStringList
hostCdDrives()
{
    QStringList found;
#ifdef Q_OS_WINDOWS
    const DWORD letters = GetLogicalDrives();
    for (int i = 0; i < 26; i++) {
        const QString root = QStringLiteral("%1:\\").arg(QChar('A' + i));
        if ((letters & (1u << i)) && (GetDriveTypeW(reinterpret_cast<LPCWSTR>(root.utf16())) == DRIVE_CDROM))
            found.append(QStringLiteral("ioctl://\\\\.\\%1:").arg(QChar('A' + i)));
    }
#elif defined(Q_OS_LINUX)
    const QDir blocks(QStringLiteral("/sys/class/block"));
    for (const QString &name : blocks.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        QFile type(blocks.filePath(name + QStringLiteral("/device/type")));
        if (type.open(QIODevice::ReadOnly | QIODevice::Text) && QTextStream(&type).readLine() == QStringLiteral("5")
            && QFile::exists(QStringLiteral("/dev/") + name))
            found.append(QStringLiteral("ioctl:///dev/") + name);
    }
#endif
    return found;
}

/* --- The kinds --- */

DriveKind
cassetteKind()
{
    DriveKind kind;
    kind.id              = QStringLiteral("cassette");
    kind.indicator       = IND_CASSETTE;
    kind.iconName        = QStringLiteral("tape");
    kind.accepts         = patterns({ "cas", "wav", "pcm", "raw", "cdr" });
    kind.menu.insertText = Words::tr("Insert a tape image…");
    kind.menu.iconName   = QStringLiteral("tape");
    kind.menu.features   = DeviceMenus::InsertProtected | DeviceMenus::NewImage | DeviceMenus::Deck | DeviceMenus::History;
    kind.menu.filters    = filters(Words::tr("Tape images"), kind.accepts);
    kind.menu.newText    = Words::tr("New cassette…");
    kind.present         = [] { return cassette_enable ? QList<int> { 0 } : QList<int> {}; };
    kind.label           = [](int, int) { return Words::tr("Cassette:"); };
    kind.title           = [](int, int) { return Words::tr("Cassette deck"); };
    kind.image           = [](int) { return fromC(cassette_fname); };
    kind.writeProtected  = [](int) { return fromC(cassette_fname).startsWith(WriteProtected) || cassette_ui_writeprot; };
    kind.history         = [](int) { return historyIn(cassette_image_history); };
    kind.state           = [](int) {
        DeviceMenus::State state;
        state.recording = !strcmp(cassette_mode, "save");
        return state;
    };
    kind.mount = [](int, const QString &image) {
        pc_cas_set_fname(cassette, nullptr);
        memset(cassette_fname, 0, sizeof(cassette_fname));
        cassette_ui_writeprot = image.startsWith(WriteProtected) ? 1 : 0;
        if (!image.isEmpty()) {
            strncpy(cassette_fname, image.toUtf8().constData(), sizeof(cassette_fname) - 1);
            pc_cas_set_fname(cassette, cassette_fname);
        }
        return QString();
    };
    kind.eject = [](int) {
        pc_cas_set_fname(cassette, nullptr);
        memset(cassette_fname, 0, sizeof(cassette_fname));
    };
    kind.act = [](int, const QString &entry, const QVariantMap &args) {
        if (entry == QStringLiteral("mode"))
            pc_cas_set_mode(cassette, args.value(QStringLiteral("index")).toInt() == 1);
        else if (entry == QStringLiteral("rewind"))
            pc_cas_rewind(cassette);
        else if (entry == QStringLiteral("end"))
            pc_cas_append(cassette);
        return QString();
    };
    kind.form = [](int, const QString &) {
        return form(Words::tr("New cassette"), Words::tr("A blank tape for the cassette deck."),
                    { nameField(QStringLiteral("tape.cas")),
                      field(QStringLiteral("record"), QStringLiteral("check"), Words::tr("Set the deck to Record when it goes in"), true) });
    };
    kind.make = [](int, const QString &, const QVariantMap &, QString &file) -> ImageJob::Work {
        file                = suffixed(file, QStringLiteral("cas"), { QStringLiteral("wav"), QStringLiteral("pcm"), QStringLiteral("raw") });
        const QString blank = file;
        return [blank](ImageProgress &) { return QFile(blank).open(QIODevice::WriteOnly); };
    };
    kind.insertMade = [mount = kind.mount](int i, const QString &, const QVariantMap &values, const QString &file) {
        const QString problem = mount(i, file);
        if (problem.isEmpty() && values.value(QStringLiteral("record")).toBool())
            pc_cas_set_mode(cassette, 1);
        return problem;
    };
    return kind;
}

DriveKind
cartridgeKind()
{
    DriveKind kind;
    kind.id              = QStringLiteral("cart");
    kind.indicator       = IND_CARTRIDGE;
    kind.iconName        = QStringLiteral("cart");
    kind.accepts         = patterns({ "a", "b", "jrc" });
    kind.menu.insertText = Words::tr("Insert a cartridge image…");
    kind.menu.iconName   = QStringLiteral("cart");
    kind.menu.features   = DeviceMenus::History;
    kind.menu.filters    = filters(Words::tr("Cartridge images"), kind.accepts);
    kind.menu.ejectText  = Words::tr("Take the cartridge out");
    kind.present         = [] { return machine_has_cartridge(machine) ? drivesWhere(CART_NUM, [](int) { return true; }) : QList<int> {}; };
    kind.label           = [](int i, int) { return Words::tr("Cart %1:").arg(i + 1); };
    kind.title           = [](int i, int) { return Words::tr("Cartridge %1").arg(i + 1); };
    kind.image           = [](int i) { return fromC(cart_fns[i]); };
    kind.writeProtected  = [](int) { return false; };
    kind.history         = [](int i) { return historyIn(cart_image_history[i]); };
    kind.mount           = [](int i, const QString &image) {
        cart_close(i);
        if (!image.isEmpty()) {
            QByteArray bytes = image.toUtf8();
            cart_load(i, bytes.data());
        }
        return QString();
    };
    kind.eject = [](int i) { cart_close(i); };
    return kind;
}

/* Every floppy size the old dialog made, the ones the drive reads first,
   and the largest common one of those picked */
QVariantMap
floppySizeField(int i)
{
    static const char *const names[] = {
        QT_TRANSLATE_NOOP("DriveKind", "160 KB · 5.25 inch, single-sided"),
        QT_TRANSLATE_NOOP("DriveKind", "180 KB · 5.25 inch, single-sided"),
        QT_TRANSLATE_NOOP("DriveKind", "320 KB · 5.25 inch"),
        QT_TRANSLATE_NOOP("DriveKind", "360 KB · 5.25 inch"),
        QT_TRANSLATE_NOOP("DriveKind", "640 KB · 3.5 inch"),
        QT_TRANSLATE_NOOP("DriveKind", "720 KB · 3.5 inch, double density"),
        QT_TRANSLATE_NOOP("DriveKind", "1.2 MB · 5.25 inch, high density"),
        QT_TRANSLATE_NOOP("DriveKind", "1.25 MB · PC-98"),
        QT_TRANSLATE_NOOP("DriveKind", "1.44 MB · 3.5 inch, high density"),
        QT_TRANSLATE_NOOP("DriveKind", "DMF 1.68 MB · 1 KB clusters"),
        QT_TRANSLATE_NOOP("DriveKind", "DMF 1.68 MB · 2 KB clusters"),
        QT_TRANSLATE_NOOP("DriveKind", "2.88 MB · 3.5 inch, extra density"),
    };
    void      *drive    = &drives[i];
    const int  maxTrack = fdd_get_type_max_track(fdd_get_type(drive));
    const bool is525    = fdd_is_525(drive);
    const bool hd       = fdd_is_hd(drive) || fdd_is_ed(drive);
    const bool ed       = fdd_is_ed(drive);
    const bool sides    = fdd_is_double_sided(drive);

    /* 1.44 MB when the drive reads none, as an unknown drive */
    const int    common = 8;
    QVariantList own;
    QVariantList others;
    int          first = -1;
    /* Its sides, its tracks and its density */
    const auto readable = [&](const disk_size_t &size) {
        if (((size.sides == 2) && !sides) || (size.tracks > maxTrack))
            return false;
        if (((size.hole == 1) && !hd) || ((size.hole == 2) && !ed))
            return false;
        return (size.hole != 1) || (is525 ? (size.sectors <= 15) : (size.sectors >= 18));
    };
    for (int k = 0; k < int(std::size(names)); k++) {
        const bool reads = readable(disk_sizes[k]);
        (reads ? own : others).append(option(Words::tr(names[k]), k));
        if (reads && (k != 7) && (k != 9) && (k != 10))
            first = k;
    }
    return field(QStringLiteral("size"), QStringLiteral("pick"), Words::tr("Size"), (first >= 0) ? first : common,
                 {
                     { QStringLiteral("options"), own + others                                        },
                     { QStringLiteral("help"),    Words::tr("The sizes this drive reads come first.") }
    });
}

DriveKind
floppyKind()
{
    DriveKind kind;
    kind.id              = QStringLiteral("floppy");
    kind.indicator       = IND_FLOPPY;
    kind.iconName        = QStringLiteral("floppy");
    /* As the old chooser took them, and CQ, which the core reads too */
    kind.dumps   = patterns({ "bin", "im?" }) + archivePatterns();
    kind.accepts = patterns({ "0??", "1??", "??0", "86f", "cq", "cq?", "d??", "flp", "hdm", "json", "td0", "*fd?", "mfm", "xdf" })
        + kind.dumps;
    kind.menu.insertText = Words::tr("Insert a disk image…");
    kind.menu.iconName   = QStringLiteral("floppy");
    kind.menu.features   = DeviceMenus::InsertProtected | DeviceMenus::NewImage | DeviceMenus::Folder | DeviceMenus::HostDrive
        | DeviceMenus::ProtectToggle | DeviceMenus::ExactCopy | DeviceMenus::History;
    kind.menu.filters    = filtersWithArchives(Words::tr("Disk images"), kind.accepts);
    kind.menu.newText    = Words::tr("New disk image…");
    kind.menu.folderText = Words::tr("Use a folder as a disk…");
    kind.menu.hostText   = Words::tr("Use a drive of this computer");
    kind.present         = [] { return fdcinited ? drivesWhere(FDD_NUM, [](int i) { return fdd_get_type(&drives[i]) != 0; }) : QList<int> {}; };
    kind.label           = [](int i, int) { return QStringLiteral("%1:").arg(QChar('A' + i)); };
    kind.title           = [](int i, int) {
        return Words::tr("%1: floppy drive, %2").arg(QChar('A' + i)).arg(fromC(fdd_getname(fdd_get_type(&drives[i]))));
    };
    kind.image          = [](int i) { return fromC(drives[i].image_path); };
    kind.writeProtected = [](int i) { return fromC(drives[i].image_path).startsWith(WriteProtected) || drives[i].writeprot; };
    kind.history        = [](int i) { return historyIn(drives[i].image_history); };
    kind.state          = [](int i) {
        DeviceMenus::State state;
        const char        *host = fdd_get_host_device(&drives[i]);
        if (host && host[0])
            state.hostDrives.append(QStringLiteral("ioctl://") + fromC(host));
        return state;
    };
    kind.mount = [](int i, const QString &image) {
        fdd_drive_t     *drive  = &drives[i];
        const QByteArray source = MediaHistory::fileOf(image).toUtf8();
        const bool       wp     = image.startsWith(WriteProtected);
        if (!source.isEmpty() && fat_image_is_source(source.constData())) {
            int result  = FAT_IMAGE_OK;
            int leftOut = 0;
            withMachineHeld([&] { result = fdd_mount_folder(drive, source.constData(), wp, &leftOut); });
            return folderProblem(result, leftOut);
        }
        QByteArray bytes = image.toUtf8();
        /* The CPU thread can poll any disk image while it is mounted */
        withMachineHeld([&] {
            fdd_close(drive);
            drive->read_only = wp ? 1 : 0;
            if (!bytes.isEmpty())
                fdd_load(drive, bytes.data());
        });
        return QString();
    };
    kind.eject = [](int i) { withMachineHeld([i] { fdd_close(&drives[i]); }); };
    kind.act   = [](int i, const QString &entry, const QVariantMap &args) {
        if (entry != QStringLiteral("export"))
            return QString();
        QByteArray file = args.value(QStringLiteral("file")).toString().toUtf8();
        int        ok   = 0;
        withMachineHeld([&] { ok = d86f_export(&drives[i], file.data()); });
        return ok ? QString() : Words::tr("The copy could not be saved there. Choose a folder you can write to.");
    };
    kind.form = [](int i, const QString &) {
        return form(Words::tr("New floppy disk"), Words::tr("For drive %1:, %2.").arg(QChar('A' + i)).arg(fromC(fdd_getname(fdd_get_type(&drives[i])))),
                    {
                        nameField(QStringLiteral("blank.img")), floppySizeField(i),
                        field(QStringLiteral("type"), QStringLiteral("segmented"), Words::tr("File type"), QStringLiteral("img"),
                              { { QStringLiteral("options"), QVariantList { option(Words::tr("Plain image"), QStringLiteral("img")), option(Words::tr("Exact layout, 86F"), QStringLiteral("86f")) } } }
                                 ),
                        field(QStringLiteral("rpm"), QStringLiteral("pick"), Words::tr("Spin speed"), 0,
                              { { QStringLiteral("enabledWhen"), QVariantMap { { QStringLiteral("field"), QStringLiteral("type") }, { QStringLiteral("value"), QStringLiteral("86f") } } },
                                                                                                                                   { QStringLiteral("options"),
                                  QVariantList { option(Words::tr("Exactly right"), 0), option(Words::tr("1% slow"), 1),
                                                 option(Words::tr("1.5% slow"), 2), option(Words::tr("2% slow"), 3) } },
                                                                                                                                   { QStringLiteral("help"), Words::tr("For 86F only: a drive that runs slow, which some copy protection needs.") } }
                                 )
        });
    };
    kind.make = [](int, const QString &, const QVariantMap &values, QString &file) -> ImageJob::Work {
        const int  size    = values.value(QStringLiteral("size")).toInt();
        const int  rpm     = values.value(QStringLiteral("rpm")).toInt();
        const bool surface = values.value(QStringLiteral("type")).toString() == QStringLiteral("86f");
        if ((size < 0) || (size >= KNOWN_DISK_SIZES))
            return {};
        file               = surface ? suffixed(file, QStringLiteral("86f"))
                                     : suffixed(file, QStringLiteral("img"), { QStringLiteral("ima"), QStringLiteral("flp"), QStringLiteral("dsk"), QStringLiteral("vfd"), QStringLiteral("fdi") });
        const QString made = file;
        const auto    type = QFileInfo(made).suffix().toLower() == QStringLiteral("fdi") ? ImageWriter::FileType::Fdi
                                                                                         : ImageWriter::FileType::Img;
        return [made, size, rpm, surface, type](ImageProgress &) {
            return surface ? ImageWriter::create86f(made, disk_sizes[size], rpm) : ImageWriter::createSectorImage(made, disk_sizes[size], type);
        };
    };
    return kind;
}

DriveKind
cdromKind()
{
    DriveKind kind;
    kind.id              = QStringLiteral("cd");
    kind.indicator       = IND_CDROM;
    kind.latched         = true;
    kind.iconName        = QStringLiteral("cd");
    /* A .bin is a raw disc image, which the core reads by its sectors'
       size; the old chooser left it out */
    kind.dumps   = archivePatterns();
    kind.accepts = patterns({ "iso", "bin", "cue", "toc", "ccd", "mds", "mdx", "b5t", "b6t", "nrg", "aaruf", "aaruformat", "aif", "chd" })
        + kind.dumps;
    kind.menu.insertText = Words::tr("Insert a disc image…");
    kind.menu.iconName   = QStringLiteral("cd");
    kind.menu.features   = DeviceMenus::Folder | DeviceMenus::HostDrive | DeviceMenus::BlankDisc | DeviceMenus::CdAudio | DeviceMenus::History;
    kind.menu.filters    = filtersWithArchives(Words::tr("Disc images"), kind.accepts);
    kind.menu.folderText = Words::tr("Use a folder as a disc…");
    kind.menu.hostText   = Words::tr("Use a drive of this computer");
    kind.present         = [] {
        return drivesWhere(CDROM_NUM, [](int i) {
            const int bus = cdrom[i].bus_type;
            if ((bus == CDROM_BUS_ATAPI) && !ideReachable())
                return false;
            if ((bus == CDROM_BUS_SCSI) && !hasAnySCSI())
                return false;
            const bool proprietary = (bus == CDROM_BUS_SONY) || (bus == CDROM_BUS_CM100) || (bus == CDROM_BUS_PHILIPS)
                || (bus == CDROM_BUS_HITACHI) || (bus == CDROM_BUS_MITSUMI) || (bus == CDROM_BUS_MKE);
            /* A Mitsumi drive needs no card on the Tandy VIS or behind a parallel port pod */
            if (proprietary && (cdrom_interface_current == 0)
                && !((bus == CDROM_BUS_MITSUMI) && ((machines[machine].init == machine_at_tandy_vis_init) || (cdrom[i].priv != nullptr))))
                return false;
            return bus != 0;
        });
    };
    kind.label = [](int i, int count) { return numbered(Words::tr("CD"), i, count) + QLatin1Char(':'); };
    kind.title = [](int i, int count) {
        const int     type = cdrom[i].type;
        const QString name = cdrom_is_bd(type) ? Words::tr("Blu-ray drive") : cdrom_is_dvd(type) ? Words::tr("DVD drive")
                                                                                                 : Words::tr("CD-ROM drive");
        return numbered(name, i, count);
    };
    kind.image          = [](int i) { return fromC(cdrom[i].image_path); };
    kind.writeProtected = [](int) { return false; };
    kind.history        = [](int i) { return historyIn(cdrom[i].image_history); };
    kind.state          = [](int i) {
        DeviceMenus::State state;
        state.hostDrives = hostCdDrives();
        state.audio      = cdrom[i].sound_on;
        return state;
    };
    kind.mount = [](int i, const QString &image) {
        QByteArray bytes    = image.toUtf8();
        const int  wasEmpty = cdrom_is_empty(i);
        cdrom_exit(i);
        memset(cdrom[i].image_path, 0, sizeof(cdrom[i].image_path));
        if (!bytes.isEmpty() && (bytes.endsWith('\\') || bytes.endsWith('/')))
            bytes[bytes.size() - 1] = QDir::separator().toLatin1();
        cdrom_load(&cdrom[i], bytes.data(), 1);
        /* Tells the machine the medium changed; from empty, straight to UNIT ATTENTION */
        if (cdrom[i].insert) {
            cdrom[i].insert(cdrom[i].priv);
            if (wasEmpty)
                cdrom[i].insert(cdrom[i].priv);
        }
        return QString();
    };
    kind.eject = [](int i) { cdrom_eject(i); };
    kind.act   = [](int i, const QString &entry, const QVariantMap &) {
        if (entry == QStringLiteral("audio")) {
            cdrom[i].sound_on ^= 1;
            config_save();
            sound_cd_thread_reset();
        }
        return QString();
    };
    kind.form = [](int, const QString &entry) {
        return form(Words::tr("New blank disc"), Words::tr("To burn from inside the machine. The disc is saved when the machine closes a session."),
                    {
                        field(QStringLiteral("kind"), QStringLiteral("segmented"), Words::tr("Kind"),
                              entry == QStringLiteral("blankCdrw") ? CD_BLANK_CDRW : CD_BLANK_CDR,
                              { { QStringLiteral("options"), QVariantList { option(Words::tr("CD-R, write once"), CD_BLANK_CDR), option(Words::tr("CD-RW, rewritable"), CD_BLANK_CDRW) } } }
                                    ),
                        nameField(QStringLiteral("burn.aaruf"))
        },
                    Words::tr("Insert the blank disc"));
    };
    kind.make = [](int, const QString &, const QVariantMap &, QString &file) -> ImageJob::Work {
        file = suffixed(file, QStringLiteral("aaruf"));
        return {};
    };
    kind.insertMade = [](int i, const QString &, const QVariantMap &values, const QString &file) {
        if (!cdrom_is_empty(i))
            return Words::tr("Take the disc out first: a blank disc goes into an empty drive.");
        if (cdrom_insert_blank(&cdrom[i], file.toUtf8().constData(), values.value(QStringLiteral("kind")).toInt()) != 0)
            return Words::tr("The blank disc could not be made.");
        return QString();
    };
    return kind;
}

DriveKind
rdiskKind()
{
    DriveKind kind;
    kind.id              = QStringLiteral("rdisk");
    kind.indicator       = IND_RDISK;
    kind.latched         = true;
    kind.iconName        = QStringLiteral("zip");
    kind.dumps           = patterns({ "im?" }) + archivePatterns();
    kind.accepts         = patterns({ "rdi", "sdi", "zdi" }) + kind.dumps;
    kind.menu.insertText = Words::tr("Insert a disk image…");
    kind.menu.iconName   = QStringLiteral("zip");
    kind.menu.features   = DeviceMenus::InsertProtected | DeviceMenus::NewImage | DeviceMenus::Folder | DeviceMenus::ProtectToggle
        | DeviceMenus::History;
    kind.menu.filters    = filtersWithArchives(Words::tr("Removable disk images"), kind.accepts);
    kind.menu.newText    = Words::tr("New disk…");
    kind.menu.folderText = Words::tr("Use a folder as a disk…");
    kind.present         = [] {
        return drivesWhere(RDISK_NUM, [](int i) {
            const int bus = rdisk_drives[i].bus_type;
            if (((bus == RDISK_BUS_ATAPI) || (bus == RDISK_BUS_IDE)) && !ideReachable())
                return false;
            if ((bus == RDISK_BUS_SCSI) && !hasAnySCSI())
                return false;
            return bus != 0;
        });
    };
    kind.label = [](int i, int count) {
        const int     type = rdisk_drives[i].type;
        const QString name = ((type >= 0) && (type < KNOWN_RDISK_DRIVE_TYPES))
            ? fromC(rdisk_types[rdisk_drive_types[type].default_media].name)
            : Words::tr("Disk");
        return numbered(name, i, count);
    };
    kind.title          = [label = kind.label](int i, int count) { return Words::tr("%1 drive").arg(label(i, count)); };
    kind.image          = [](int i) { return fromC(rdisk_drives[i].image_path); };
    kind.writeProtected = [](int i) { return fromC(rdisk_drives[i].image_path).startsWith(WriteProtected) || rdisk_drives[i].read_only; };
    kind.history        = [](int i) { return historyIn(rdisk_drives[i].image_history); };
    kind.previous       = [](int i) { return fromC(rdisk_drives[i].prev_image_path); };
    kind.mount          = [](int i, const QString &image) {
        auto *dev = static_cast<rdisk_t *>(rdisk_drives[i].priv);
        return mountScsiStyle(
            rdisk_drives[i], dev, rdisk_is_empty(i), image, [](rdisk_t *d) { rdisk_disk_close(d); },
            [](rdisk_t *d, char *fn) { rdisk_load(d, fn, 1); }, [](rdisk_t *d, char *fn, int *left) { return rdisk_mount_folder(d, fn, 1, left); },
            [](rdisk_t *d) { rdisk_insert(d); });
    };
    kind.eject = [](int i) {
        ejectScsiStyle(rdisk_drives[i], static_cast<rdisk_t *>(rdisk_drives[i].priv), [](rdisk_t *d) { rdisk_disk_close(d); }, [](rdisk_t *d) { rdisk_insert(d); });
    };
    kind.form = [](int i, const QString &) {
        return form(Words::tr("New removable disk"), Words::tr("A blank disk for this drive."),
                    { nameField(QStringLiteral("disk.img")),
                      mediumField(rdisk_drive_types, KNOWN_RDISK_DRIVE_TYPES, rdisk_drives[i].type, rdisk_types, KNOWN_RDISK_TYPES),
                      fileTypeField(Words::tr("With a header, ZDI"), QStringLiteral("zdi")) });
    };
    kind.make = [](int, const QString &, const QVariantMap &values, QString &file) -> ImageJob::Work {
        const int  medium = values.value(QStringLiteral("size")).toInt();
        const bool header = values.value(QStringLiteral("type")).toString() == QStringLiteral("zdi");
        if ((medium < 0) || (medium >= KNOWN_RDISK_TYPES))
            return {};
        file               = suffixed(file, header ? QStringLiteral("zdi") : QStringLiteral("img"), { QStringLiteral("rdi"), QStringLiteral("ima") });
        const QString made = file;
        return [made, medium, header](ImageProgress &progress) {
            return ImageWriter::createRDiskSectorImage(made, rdisk_types[medium].sectors, rdisk_types[medium].bytes_per_sector,
                                                       header ? ImageWriter::FileType::Zdi : ImageWriter::FileType::Img, progress);
        };
    };
    kind.insertMade = [mount = kind.mount](int i, const QString &, const QVariantMap &values, const QString &file) {
        rdisk_drives[i].medium_type = values.value(QStringLiteral("size")).toInt();
        return mount(i, file);
    };
    return kind;
}

DriveKind
moKind()
{
    DriveKind kind;
    kind.id              = QStringLiteral("mo");
    kind.indicator       = IND_MO;
    kind.latched         = true;
    kind.iconName        = QStringLiteral("mo");
    kind.dumps           = patterns({ "im?" }) + archivePatterns();
    kind.accepts         = patterns({ "mdi" }) + kind.dumps;
    kind.menu.insertText = Words::tr("Insert a disk image…");
    kind.menu.iconName   = QStringLiteral("mo");
    kind.menu.features   = DeviceMenus::InsertProtected | DeviceMenus::NewImage | DeviceMenus::Folder | DeviceMenus::ProtectToggle
        | DeviceMenus::History;
    kind.menu.filters    = filtersWithArchives(Words::tr("Magneto-optical images"), kind.accepts);
    kind.menu.newText    = Words::tr("New disk…");
    kind.menu.folderText = Words::tr("Use a folder as a disk…");
    kind.present         = [] {
        return drivesWhere(MO_NUM, [](int i) {
            const int bus = mo_drives[i].bus_type;
            if ((bus == MO_BUS_ATAPI) && !ideReachable())
                return false;
            if ((bus == MO_BUS_SCSI) && !hasAnySCSI())
                return false;
            return bus != 0;
        });
    };
    kind.label          = [](int i, int count) { return numbered(Words::tr("MO"), i, count); };
    kind.title          = [](int i, int count) { return numbered(Words::tr("Magneto-optical drive"), i, count); };
    kind.image          = [](int i) { return fromC(mo_drives[i].image_path); };
    kind.writeProtected = [](int i) { return fromC(mo_drives[i].image_path).startsWith(WriteProtected) || mo_drives[i].read_only; };
    kind.history        = [](int i) { return historyIn(mo_drives[i].image_history); };
    kind.previous       = [](int i) { return fromC(mo_drives[i].prev_image_path); };
    kind.mount          = [](int i, const QString &image) {
        auto *dev = static_cast<mo_t *>(mo_drives[i].priv);
        return mountScsiStyle(
            mo_drives[i], dev, mo_is_empty(i), image, [](mo_t *d) { mo_disk_close(d); }, [](mo_t *d, char *fn) { mo_load(d, fn, 1); },
            [](mo_t *d, char *fn, int *left) { return mo_mount_folder(d, fn, 1, left); }, [](mo_t *d) { mo_insert(d); });
    };
    kind.eject = [](int i) {
        ejectScsiStyle(mo_drives[i], static_cast<mo_t *>(mo_drives[i].priv), [](mo_t *d) { mo_disk_close(d); }, [](mo_t *d) { mo_insert(d); });
    };
    kind.form = [](int i, const QString &) {
        return form(Words::tr("New magneto-optical disk"), Words::tr("A blank disk for this drive."),
                    { nameField(QStringLiteral("disk.img")),
                      mediumField(mo_drive_types, KNOWN_MO_DRIVE_TYPES, mo_drives[i].type, mo_types, KNOWN_MO_DISK_TYPES),
                      fileTypeField(Words::tr("With a header, MDI"), QStringLiteral("mdi")) });
    };
    kind.make = [](int, const QString &, const QVariantMap &values, QString &file) -> ImageJob::Work {
        const int  medium = values.value(QStringLiteral("size")).toInt();
        const bool header = values.value(QStringLiteral("type")).toString() == QStringLiteral("mdi");
        if ((medium < 0) || (medium >= KNOWN_MO_TYPES))
            return {};
        file               = suffixed(file, header ? QStringLiteral("mdi") : QStringLiteral("img"), { QStringLiteral("ima") });
        const QString made = file;
        return [made, medium, header](ImageProgress &progress) {
            return ImageWriter::createMoSectorImage(made, medium, header ? ImageWriter::FileType::Mdi : ImageWriter::FileType::Img, progress);
        };
    };
    kind.insertMade = [mount = kind.mount](int i, const QString &, const QVariantMap &values, const QString &file) {
        mo_drives[i].medium_type = values.value(QStringLiteral("size")).toInt();
        return mount(i, file);
    };
    return kind;
}

DriveKind
tapeKind()
{
    DriveKind kind;
    kind.id              = QStringLiteral("tape");
    kind.indicator       = IND_TAPE;
    kind.latched         = true;
    kind.iconName        = QStringLiteral("tape");
    kind.accepts         = patterns({ "tap" });
    kind.menu.insertText = Words::tr("Insert a tape image…");
    kind.menu.iconName   = QStringLiteral("tape");
    kind.menu.features   = DeviceMenus::InsertProtected | DeviceMenus::NewImage | DeviceMenus::ProtectToggle | DeviceMenus::History;
    kind.menu.filters    = filters(Words::tr("Tape images"), kind.accepts);
    kind.menu.newText    = Words::tr("New tape…");
    kind.present         = [] {
        return drivesWhere(TAPE_NUM, [](int i) {
            const int bus = tape_drives[i].bus_type;
            if ((bus == TAPE_BUS_ATAPI) && !ideReachable())
                return false;
            if ((bus == TAPE_BUS_SCSI) && !hasAnySCSI())
                return false;
            /* A parallel-port tape needs the port it sits on */
            if ((bus == TAPE_BUS_LPT) && !lpt_ports[tape_drives[i].lpt_port].enabled)
                return false;
            return bus != 0;
        });
    };
    kind.label          = [](int i, int count) { return numbered(Words::tr("Tape"), i, count); };
    kind.title          = [](int i, int count) { return numbered(Words::tr("Tape drive"), i, count); };
    kind.image          = [](int i) { return fromC(tape_drives[i].image_path); };
    kind.writeProtected = [](int i) { return fromC(tape_drives[i].image_path).startsWith(WriteProtected) || tape_drives[i].read_only; };
    kind.history        = [](int i) { return historyIn(tape_drives[i].image_history); };
    /* A tape on the floppy controller or a parallel port has none of
       before: what is still set for the drive goes back in */
    kind.previous = [](int i) {
        if ((tape_drives[i].bus_type != TAPE_BUS_FDC) && (tape_drives[i].bus_type != TAPE_BUS_LPT))
            return fromC(tape_drives[i].prev_image_path);
        const QString image = fromC(tape_drives[i].image_path);
        return (tape_drives[i].read_only && !image.isEmpty() && !image.startsWith(WriteProtected)) ? WriteProtected + image : image;
    };
    kind.mount          = [](int i, const QString &image) {
        /* The floppy-tape and Ditto cores take care of their own images */
        if ((tape_drives[i].bus_type == TAPE_BUS_FDC) || (tape_drives[i].bus_type == TAPE_BUS_LPT)) {
            if (image.isEmpty())
                tape_drive_eject(i);
            else
                tape_drive_mount(i, image.toUtf8().constData(), image.startsWith(WriteProtected));
            return QString();
        }
        auto *dev = static_cast<tape_t *>(tape_drives[i].priv);
        return mountScsiStyle(
            tape_drives[i], dev, tape_drives[i].fp == nullptr, image, [](tape_t *d) { tape_disk_close(d); },
            [](tape_t *d, char *fn) { tape_load(d, fn, 1); }, nullptr, [](tape_t *d) { tape_insert(d); });
    };
    kind.eject = [](int i) {
        if ((tape_drives[i].bus_type == TAPE_BUS_FDC) || (tape_drives[i].bus_type == TAPE_BUS_LPT)) {
            tape_drive_eject(i);
            return;
        }
        ejectScsiStyle(tape_drives[i], static_cast<tape_t *>(tape_drives[i].priv), [](tape_t *d) { tape_disk_close(d); }, [](tape_t *d) { tape_insert(d); });
    };
    kind.form = [](int i, const QString &) {
        return form(Words::tr("New tape"), Words::tr("A blank tape for this drive."),
                    { nameField(QStringLiteral("tape.tap")),
                      mediumField(tape_drive_types, KNOWN_TAPE_DRIVE_TYPES, tape_drives[i].type, tape_types, KNOWN_TAPE_TYPES) });
    };
    kind.make = [](int, const QString &, const QVariantMap &values, QString &file) -> ImageJob::Work {
        const int medium = values.value(QStringLiteral("size")).toInt();
        if ((medium < 0) || (medium >= KNOWN_TAPE_TYPES))
            return {};
        file               = suffixed(file, QStringLiteral("tap"));
        const QString made = file;
        return [made, medium](ImageProgress &progress) { return ImageWriter::createTapeSectorImage(made, medium, progress); };
    };
    kind.insertMade = [mount = kind.mount](int i, const QString &, const QVariantMap &values, const QString &file) {
        tape_drives[i].medium_type = values.value(QStringLiteral("size")).toInt();
        return mount(i, file);
    };
    return kind;
}

DriveKind
mdKind()
{
    DriveKind kind;
    kind.id              = QStringLiteral("md");
    kind.indicator       = IND_MD;
    kind.latched         = true;
    kind.iconName        = QStringLiteral("mo");
    kind.dumps           = patterns({ "img" });
    kind.accepts         = patterns({ "mdi" }) + kind.dumps;
    kind.menu.insertText = Words::tr("Insert a disc image…");
    kind.menu.iconName   = QStringLiteral("mo");
    kind.menu.features   = DeviceMenus::InsertProtected | DeviceMenus::NewImage | DeviceMenus::ProtectToggle | DeviceMenus::History;
    kind.menu.filters    = filters(Words::tr("MD DATA images"), kind.accepts);
    kind.menu.newText    = Words::tr("New MD DATA disc…");
    kind.present         = [] {
        return hasAnySCSI() ? drivesWhere(MD_NUM, [](int i) { return md_drives[i].bus_type == MD_BUS_SCSI; }) : QList<int> {};
    };
    kind.label          = [](int i, int count) { return numbered(Words::tr("MD"), i, count); };
    kind.title          = [](int i, int count) { return numbered(Words::tr("MD DATA drive"), i, count); };
    kind.image          = [](int i) { return fromC(md_drives[i].image_path); };
    kind.writeProtected = [](int i) { return fromC(md_drives[i].image_path).startsWith(WriteProtected) || md_drives[i].read_only; };
    kind.history        = [](int i) { return historyIn(md_drives[i].image_history); };
    kind.previous       = [](int i) { return fromC(md_drives[i].prev_image_path); };
    kind.mount          = [](int i, const QString &image) {
        auto *dev = static_cast<md_t *>(md_drives[i].priv);
        return mountScsiStyle(
            md_drives[i], dev, md_is_empty(i), image, [](md_t *d) { md_disk_close(d); }, [](md_t *d, char *fn) { md_load(d, fn, 1); },
            nullptr, [](md_t *d) { md_insert(d); });
    };
    kind.eject = [](int i) {
        ejectScsiStyle(md_drives[i], static_cast<md_t *>(md_drives[i].priv), [](md_t *d) { md_disk_close(d); }, [](md_t *d) { md_insert(d); });
    };
    kind.form = [](int, const QString &) {
        return form(Words::tr("New MD DATA disc"), Words::tr("For the MD DATA drive."),
                    {
                        nameField(QStringLiteral("disc.img")),
                        field(QStringLiteral("size"), QStringLiteral("text"), Words::tr("Size"), Words::tr("140 MB"),
                              { { QStringLiteral("help"), Words::tr("MD DATA discs come in one size.") } }
                                 )
        });
    };
    kind.make = [](int, const QString &, const QVariantMap &, QString &file) -> ImageJob::Work {
        file               = suffixed(file, QStringLiteral("img"), { QStringLiteral("mdi") });
        const QString made = file;
        return [made](ImageProgress &) { return md_create_image(made.toUtf8().constData()) == 0; };
    };
    return kind;
}

} // namespace

QString
machineFile(const QString &name)
{
    const QFileInfo info(name);
    if (name.isEmpty() || !info.isRelative())
        return name;
    return QDir(fromC(usr_path)).filePath(name);
}

void
withMachineHeld(const std::function<void()> &work)
{
    runctl_pause_wait(RUN_PAUSE_SYNC);
    work();
    runctl_resume(RUN_PAUSE_SYNC);
}

const QList<DriveKind> &
driveKinds()
{
    static const QList<DriveKind> kinds { cassetteKind(), cartridgeKind(), floppyKind(), cdromKind(), rdiskKind(),
                                          moKind(), tapeKind(), mdKind(), pcCardKind(), usbPortKind() };
    return kinds;
}

const DriveKind *
driveKind(const QString &id)
{
    for (const DriveKind &kind : driveKinds()) {
        if (kind.id == id)
            return &kind;
    }
    return nullptr;
}

QString
insertImage(const DriveKind &kind, int drive, const QString &image)
{
    MediaHistory  history = kind.history(drive);
    const QString was     = kind.image(drive);
    const QString problem = kind.mount(drive, image);
    const QString now     = kind.image(drive);
    /* A port takes its image later, and keeps its own list. The image
       taken out stays there too, so the user can go back to it. */
    if (!now.isEmpty() && (now != was)) {
        history.add(was);
        history.add(now);
    }
    config_save();
    return problem;
}

void
ejectImage(const DriveKind &kind, int drive)
{
    MediaHistory  history = kind.history(drive);
    const QString was     = kind.image(drive);
    kind.eject(drive);
    if (!was.isEmpty())
        history.add(was);
    config_save();
}
