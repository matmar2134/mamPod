#include "device/SysInfoReader.h"

#include <QXmlStreamReader>

namespace mampod {

QHash<QString, QString> SysInfoReader::topLevelValues(const QByteArray& xml) {
    QHash<QString, QString> values;
    QXmlStreamReader reader(xml);
    int depth = 0;  // nesting of <dict>/<array>; the top-level dict is depth 1
    QString key;
    while (!reader.atEnd()) {
        reader.readNext();
        if (reader.isStartElement()) {
            const auto name = reader.name();
            if (name == u"dict" || name == u"array") {
                ++depth;
                key.clear();
            } else if (depth == 1 && name == u"key") {
                key = reader.readElementText();
            } else if (depth == 1 && !key.isEmpty()) {
                if (name == u"true" || name == u"false") {
                    values.insert(key, name.toString());
                } else {
                    values.insert(key, reader.readElementText().trimmed());
                }
                key.clear();
            }
        } else if (reader.isEndElement()) {
            const auto name = reader.name();
            if (name == u"dict" || name == u"array") --depth;
        }
    }
    return values;
}

}  // namespace mampod
