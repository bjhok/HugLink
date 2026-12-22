#pragma once
#include "frame_gate.h"
#include "evidence.h"
#include <QRegularExpression>

namespace hug {
// Observation-local feedback. Never invent a click or authorize a new action.
struct Progress {
    QImage current, priorScroll;
    int scrolls=0, direction=0, interactions=0, selections=0;
    bool stalled=false, returned=false, audited=false, checking=false, singleClick=false;
    void resetView() {
        current={};
        priorScroll={};
        direction=scrolls=0;
        stalled=returned=singleClick=false;
    }

    static QString guidance() {
        return QStringLiteral(" Compare the latest picture against the entire original task. "
            "Act on visible relevant items before scrolling away. After a selection or edit, verify the result, "
            "then continue with the next unfinished part within the requested scope. A focus change, a scroll, "
            "or one completed item is not proof of overall completion. Scroll in small increments with overlap "
            "only when needed. Do not skip visible work, re-toggle selected options or repeat uncertain input. "
            "Stop for missing information, permission or a consequential confirmation. Report any remaining work honestly.");
    }
    void observed(const QImage &image,const std::optional<Action> &last,Evidence result) {
        auto next=FrameGate::thumbnail(image);
        if (last && last->kind==Kind::Scroll) {
            stalled=FrameGate::similar(current,next);
            returned=FrameGate::similar(priorScroll,next) && !stalled;
            priorScroll=current;
            direction=last->amount;
            ++scrolls;
        } else if (last && last->kind!=Kind::Move) {
            priorScroll={};
            direction=scrolls=0;
            stalled=returned=false;
            ++interactions;
            singleClick=interactions==1 && last->kind==Kind::Click;
            if (result==Evidence::Selected) ++selections;
        } else if (!FrameGate::similar(current,next)) {
            stalled=returned=false;
        }
        current=std::move(next);
    }
    bool repeatedScroll(const Action &a) const {
        return a.kind==Kind::Scroll && ((stalled && a.amount*direction>0) || (returned && a.amount*direction<0));
    }
    QString summary() const {
        QString text=QStringLiteral(" 已观察到的非滚动操作 %1 次，确认选中 %2 次，连续滚动 %3 次。操作次数不代表任务完成。")
            .arg(interactions).arg(selections).arg(scrolls);
        if (stalled) text+=QStringLiteral(" 滚动后画面基本未变。请检查焦点、滚动区域和页面边界，不要继续空滚。");
        else if (returned) text+=QStringLiteral(" 已滚回先前画面，避免来回滚动。");
        if (scrolls) text+=QStringLiteral(" 先检查当前可见内容中未处理的目标。");
        if (checking) text+=QStringLiteral(" 结束前复核：对照原始请求检查是否只完成了其中一步。只继续用户已明确授权的剩余操作，若已完成、需要确认或受阻则直接说明。");
        return text;
    }
    // A single extra observation for a likely premature success claim. This
    // never generates input and does not re-open a question or a blocker.
    bool review(const QString &goal,const QString &answer,bool done=false) {
        if (audited || (!scrolls && !singleClick)) return false;
        static const QRegularExpression multi(QStringLiteral(
            R"(所有|全部|逐[个一项题]|依次|批量|每[个项题]|然后|并且|答题|做题|[两二三四五六七八九十2-9]个|\b(all|every|each|both|then|quiz)\b)"),QRegularExpression::CaseInsensitiveOption);
        static const QRegularExpression blocked(QStringLiteral(
            R"([?？]|无法|不能|没有|尚未|未完成|失败|需要|请|确认|是否|权限|暂停|停止|不确定|手动|受阻|取消|拒绝|\b(no|not|cannot|unable|need|please|confirm|blocked|stop|failed|permission|cancel|halt)\b)"),QRegularExpression::CaseInsensitiveOption);
        static const QRegularExpression success(QStringLiteral(
            R"(完成|已选|已填|已处理|已操作|已点击|已勾|已滚动|\b(done|completed|selected|clicked|finished|filled)\b)"),QRegularExpression::CaseInsensitiveOption);
        if (!multi.match(goal).hasMatch() || (!done && (blocked.match(answer).hasMatch() || !success.match(answer).hasMatch()))) return false;
        checking=audited=true;
        return true;
    }
};
}
