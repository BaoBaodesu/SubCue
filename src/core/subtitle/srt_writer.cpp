#include "subtitle/srt_writer.h"

#include "subtitle/timecode.h"

#include <QtCore/QSaveFile>
#include <QtCore/QRegularExpression>

namespace subcue {

QString SrtWriter::build(const QList<Subtitle> &subtitles)
{
    static const QRegularExpression blankLines(QStringLiteral("\\n(?:[^\\S\\n]*\\n)+"));
    QStringList blocks;
    int outputIndex = 1;
    for (const Subtitle &subtitle : subtitles) {
        if (!subtitle.isExportable()) continue;
        QString text = subtitle.text;
        text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
        text.replace(QChar(u'\r'), QChar(u'\n'));
        text.replace(blankLines, QStringLiteral("\n"));
        blocks.append(QStringLiteral("%1\n%2 --> %3\n%4")
            .arg(outputIndex++)
            .arg(timecode::formatSrt(subtitle.start), timecode::formatSrt(subtitle.end),
                 text));
    }
    return blocks.isEmpty() ? QString() : blocks.join(QStringLiteral("\n\n")) + QChar(u'\n');
}

bool SrtWriter::save(const QString &path, const QList<Subtitle> &subtitles, QString *errorMessage)
{
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        if (errorMessage) *errorMessage = file.errorString();
        return false;
    }
    const QByteArray data = build(subtitles).toUtf8();
    if (file.write(data) != data.size() || !file.commit()) {
        if (errorMessage) *errorMessage = file.errorString();
        return false;
    }
    return true;
}

} // namespace subcue
