#include "desktop/device.h"

#include "hardware/sysfs.h"

#include <QHash>

namespace device {

namespace {

const QHash<QString, QString> &vendors() {
    static const QHash<QString, QString> v{
        {"asustek", "ASUS"},  {"lenovo", "Lenovo"},     {"hewlett", "HP"},          {"hp", "HP"},
        {"dell", "Dell"},     {"micro-star", "MSI"},    {"acer", "Acer"},           {"gigabyte", "Gigabyte"},
        {"razer", "Razer"},   {"samsung", "Samsung"},   {"microsoft", "Microsoft"}, {"framework", "Framework"},
        {"tuxedo", "TUXEDO"}, {"system76", "System76"}, {"huawei", "Huawei"},       {"xiaomi", "Xiaomi"}};
    return v;
}
bool placeholder(const QString &s) {
    static const QStringList p{"",
                               "to be filled by o.e.m.",
                               "system product name",
                               "system manufacturer",
                               "default string",
                               "not applicable",
                               "none",
                               "system version",
                               "0123456789"};
    return p.contains(s.toLower());
}

} // namespace

QString cpuModel() {
    for (const QString &ln : sysfs::read(QStringLiteral("proc/cpuinfo")).value_or(QString()).split(QLatin1Char('\n')))
        if (ln.startsWith(QLatin1String("model name"))) return ln.section(QLatin1Char(':'), 1).trimmed();
    return {};
}

QString name() {
    auto r = [](const char *f) {
        return sysfs::read(QStringLiteral("sys/class/dmi/id/") + QLatin1String(f)).value_or(QString()).trimmed();
    };
    QString vendor = r("sys_vendor"), product = r("product_name");
    const QString version = r("product_version");
    if (placeholder(vendor)) vendor.clear();
    if (placeholder(product)) product.clear();
    // Lenovo: product_name is a machine type ("82JU"), the model is in product_version
    if (vendor.toLower().startsWith(QLatin1String("lenovo")) && !placeholder(version)) product = version;
    // ASUS repeats the model code: "... FA507NVR_FA507NVR"
    QStringList words;
    for (const QString &w : product.split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
        const QStringList parts = w.split(QLatin1Char('_'));
        bool same = parts.size() > 1;
        for (const QString &p : parts) same = same && p == parts.first();
        words << (same ? parts.first() : w);
    }
    QString name = words.join(QLatin1Char(' '));
    QString shortName;
    for (auto it = vendors().begin(); it != vendors().end(); ++it)
        if (vendor.toLower().startsWith(it.key())) shortName = it.value();
    if (shortName.isEmpty() && !vendor.isEmpty()) shortName = vendor.section(QLatin1Char(' '), 0, 0);
    if (!shortName.isEmpty() && !name.toLower().startsWith(shortName.toLower()))
        name = (shortName + QLatin1Char(' ') + name).trimmed();
    return name.isEmpty() ? QStringLiteral("This laptop") : name;
}

} // namespace device
