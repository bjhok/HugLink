#pragma once
#include <QDateTime>
#include <QDir>
#include <QHash>
#include <QRegularExpression>
#include <QStandardPaths>

namespace hug {
// Task-local metadata only. Never open files or serialize a directory listing.
struct DownloadWatch {
    using Stamp=QPair<qint64,qint64>;
    struct Folder {
        QString path,label;
        QHash<QString,Stamp> initial,previous;
    };
    QList<Folder> folders;
    QString feedback;
    bool initialized=false;
    static QHash<QString,Stamp> files(const QString &path) {
        QHash<QString,Stamp> result;
        const auto entries=QDir(path).entryInfoList(QDir::Files|QDir::NoSymLinks,QDir::NoSort);
        static const QStringList partial{"crdownload","part","partial","tmp","download","opdownload"};
        for (const auto &item:entries) {
            if (partial.contains(item.suffix().toLower())) continue;
            result.insert(item.fileName(),{item.size(),item.lastModified().toMSecsSinceEpoch()});
        }
        return result;
    }
    void begin(const QString &path,const QString &label) {
        if (path.isEmpty() || !QDir(path).exists()) return;
        for (const auto &folder:folders)
            if (!folder.path.compare(path,Qt::CaseInsensitive)) return;
        const auto existing=files(path);
        folders.append(Folder{path,label,existing,existing});
    }
    void observe(const QString &goal,const QString &visible) {
        if (!initialized) {
            initialized=true;
            static const QRegularExpression download(QStringLiteral(R"(下载|另存为|\bdownload(?:s|ing)?\b)"),QRegularExpression::CaseInsensitiveOption);
            if (!download.match(goal).hasMatch()) return;
            begin(QStandardPaths::writableLocation(QStandardPaths::DesktopLocation),QStringLiteral("桌面"));
            begin(QStandardPaths::writableLocation(QStandardPaths::DownloadLocation),QStringLiteral("下载目录"));
        }
        if (folders.isEmpty()) return;
        QStringList updates;
        for (auto &folder:folders) {
            auto now=files(folder.path);
            int stable=0,pending=0,duplicates=0,matched=0;
            static const QRegularExpression suffix(QStringLiteral(R"( \(\d+\)(?=\.[^.]+$))"));
            for (auto it=now.cbegin();it!=now.cend();++it) {
                if (folder.initial.contains(it.key()) && folder.initial.value(it.key())==it.value()) continue;
                if (it.value().first<=0 || folder.previous.value(it.key())!=it.value()) { ++pending; continue; }
                ++stable;
                auto original=it.key();
                original.remove(suffix);
                if (original!=it.key() && now.contains(original)) ++duplicates;
                if (goal.contains(original,Qt::CaseInsensitive) || visible.contains(original,Qt::CaseInsensitive)) ++matched;
            }
            folder.previous=std::move(now);
            updates<<QStringLiteral("%1新增或更新且连续两次大小和修改时间稳定 %2 个，名称与请求或可见提示相符 %3 个，疑似重名副本 %4 个，未稳定 %5 个")
                .arg(folder.label).arg(stable).arg(matched).arg(duplicates).arg(pending);
        }
        feedback=updates.join(QStringLiteral("；"))+QStringLiteral("。文件变化可能无关。核对文件名、下载状态和目标位置后再判断，避免重复下载。");
    }
};
}
