#include "selection.h"
#ifdef HUG_NATIVE
#include <oleacc.h>
#include <wrl/client.h>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

namespace hug {
namespace {
using Microsoft::WRL::ComPtr;
struct Value {
    VARIANT v{};
    Value() = default;
    Value(const Value &) = delete;
    ~Value() { VariantClear(&v); }
    bool get(IDispatch *obj, const wchar_t *property) {
        if (!obj) return false;
        DISPID id{};
        LPOLESTR name = const_cast<LPOLESTR>(property);
        if (FAILED(obj->GetIDsOfNames(IID_NULL,&name,1,LOCALE_USER_DEFAULT,&id))) return false;
        DISPPARAMS args{};
        return SUCCEEDED(obj->Invoke(id,IID_NULL,LOCALE_USER_DEFAULT,DISPATCH_PROPERTYGET,&args,&v,nullptr,nullptr));
    }
    IDispatch *object() const { return v.vt == VT_DISPATCH ? v.pdispVal : nullptr; }
    int count() const { return v.vt == VT_I4 ? int(v.lVal) : -1; }
};
QJsonValue cell(const VARIANT &v) {
    switch (v.vt) {
    case VT_EMPTY: case VT_NULL: return QJsonValue(QJsonValue::Null);
    case VT_BOOL: return v.boolVal != VARIANT_FALSE;
    case VT_I4: return int(v.lVal);
    case VT_R8: if (qIsFinite(v.dblVal)) return v.dblVal; break;
    case VT_BSTR:
        if (!v.bstrVal) return QStringLiteral("");
        if (SysStringLen(v.bstrVal) <= 4096) return QString::fromWCharArray(v.bstrVal, SysStringLen(v.bstrVal));
        break;
    }
    return QJsonValue(QJsonValue::Undefined);
}
struct Host { const wchar_t *name; HWND hwnd{}; };
BOOL CALLBACK findChild(HWND child, LPARAM data) {
    auto &host = *reinterpret_cast<Host *>(data);
    wchar_t name[64]{};
    if (IsWindowVisible(child) && GetClassNameW(child,name,64) && !wcscmp(name,host.name)) {
        if (host.hwnd) { host.hwnd=nullptr; return FALSE; } // ambiguous: never pick another pane
        host.hwnd = child;
    }
    return TRUE;
}
QString serialize(const QJsonObject &obj) {
    const auto bytes = QJsonDocument(obj).toJson(QJsonDocument::Compact);
    return bytes.size() <= 16384 ? QString::fromUtf8(bytes) : QString{};
}
QString selectionOf(HWND child, bool excel) {
    ComPtr<IDispatch> window;
    if (FAILED(AccessibleObjectFromWindow(child,OBJID_NATIVEOM,IID_IDispatch,
            reinterpret_cast<void **>(window.GetAddressOf()))) || !window) return {};
    Value selection, data;
    if (!selection.get(window.Get(),excel ? L"RangeSelection" : L"Selection")) return {};
    auto range = selection.object();
    if (!excel) {
        Value start,end;
        if (!start.get(range,L"Start") || !end.get(range,L"End") || start.count()<0 || end.count()<=start.count() ||
            end.count()-start.count()>4096 || !data.get(range,L"Text") || data.v.vt!=VT_BSTR) return {};
        const auto text = cell(data.v);
        return text.isString() ? serialize({{"wordSelection",text}}) : QString{};
    }
    Value areas,areaCount,count;
    if (!areas.get(range,L"Areas") || !areaCount.get(areas.object(),L"Count") || areaCount.count()!=1 ||
        !count.get(range,L"Count") || count.count()<1 || count.count()>200 || !data.get(range,L"Value2")) return {};
    return excelSelection(data.v);
}
}
QString excelSelection(const VARIANT &value) {
    QJsonArray rows;
    if (value.vt == (VT_ARRAY | VT_VARIANT)) {
        auto array = value.parray;
        LONG r{},h{},c{},w{};
        if (!array || SafeArrayGetDim(array)!=2 || SafeArrayGetElemsize(array)!=sizeof(VARIANT) ||
            FAILED(SafeArrayGetLBound(array,1,&r)) || FAILED(SafeArrayGetUBound(array,1,&h)) ||
            FAILED(SafeArrayGetLBound(array,2,&c)) || FAILED(SafeArrayGetUBound(array,2,&w)) ||
            r!=1 || c!=1 || h<1 || w<1 || qint64(h)*w>200) return {};
        for (LONG row=1; row<=h; ++row) {
            QJsonArray cells;
            for (LONG col=1; col<=w; ++col) {
                LONG indices[]{row,col};
                Value element;
                if (FAILED(SafeArrayGetElement(array,indices,&element.v))) return {};
                auto item = cell(element.v);
                if (item.isUndefined()) return {};
                cells.append(item);
            }
            rows.append(cells);
        }
    } else {
        auto item = cell(value);
        if (item.isUndefined()) return {};
        rows.append(QJsonArray{item});
    }
    return serialize({{"excelSelectionValue2",rows}});
}
QString officeSelection(const Target &target) {
    if (!target.current()) return {};
    auto process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,target.pid);
    if (!process) return {};
    wchar_t path[1024];
    DWORD size = 1024;
    const bool ok = QueryFullProcessImageNameW(process,0,path,&size);
    CloseHandle(process);
    if (!ok) return {};
    const auto app = QFileInfo(QString::fromWCharArray(path,size)).fileName().toLower();
    const bool excel = app == "excel.exe";
    if (!excel && app != "winword.exe") return {};
    Host host{excel ? L"EXCEL7" : L"_WwG"};
    EnumChildWindows(target.window,findChild,reinterpret_cast<LPARAM>(&host));
    DWORD pid{};
    if (!host.hwnd || !GetWindowThreadProcessId(host.hwnd,&pid) || pid!=target.pid || !target.current()) return {};
    if (FAILED(CoInitializeEx(nullptr,COINIT_MULTITHREADED))) return {};
    const auto data = selectionOf(host.hwnd,excel);
    CoUninitialize();
    return target.current() ? data : QString{};
}
}
#else
namespace hug { QString officeSelection(const Target &) { return {}; } }
#endif
