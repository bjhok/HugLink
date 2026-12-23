#include "automation.h"
#ifdef HUG_NATIVE
#include <UIAutomation.h>
#include <QElapsedTimer>
#include <deque>
#include <wrl/client.h>

namespace hug {
using Microsoft::WRL::ComPtr;
namespace {
struct Apartment {
    HRESULT result = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ~Apartment() { if (SUCCEEDED(result)) CoUninitialize(); }
};
QString idFrom(SAFEARRAY *array) {
    if (!array || SafeArrayGetElemsize(array) != sizeof(int)) return {};
    LONG lo{}, hi{};
    QStringList parts;
    if (SafeArrayGetDim(array) == 1 && SUCCEEDED(SafeArrayGetLBound(array, 1, &lo)) &&
        SUCCEEDED(SafeArrayGetUBound(array, 1, &hi)) && lo >= 0 && hi < 64) {
        for (LONG i = lo; i <= hi; ++i) {
            int value{};
            if (FAILED(SafeArrayGetElement(array, &i, &value))) { parts.clear(); break; }
            parts << QString::number(value);
        }
    }
    return parts.join(':');
}
QString runtimeId(IUIAutomationElement *element) {
    SAFEARRAY *array{};
    if (FAILED(element->GetRuntimeId(&array)) || !array) return {};
    auto id = idFrom(array);
    SafeArrayDestroy(array);
    return id;
}
QString roleOf(int type) {
    switch (type) {
    case UIA_HyperlinkControlTypeId: return "link";
    case UIA_WindowControlTypeId: return "window";
    case UIA_MenuItemControlTypeId: return "menu item";
    case UIA_TextControlTypeId: return "text";
    case UIA_TreeItemControlTypeId: return "tree item";
    case UIA_DataItemControlTypeId: return "data item";
    case UIA_TableControlTypeId: return "table";
    case UIA_ScrollBarControlTypeId: return "scrollbar";
    case UIA_SliderControlTypeId: return "slider";
    case UIA_EditControlTypeId: return "edit";
    case UIA_DocumentControlTypeId: return "document";
    case UIA_ButtonControlTypeId: return "button";
    case UIA_CheckBoxControlTypeId: return "checkbox";
    case UIA_RadioButtonControlTypeId: return "radio";
    case UIA_ListItemControlTypeId: return "list item";
    case UIA_TabItemControlTypeId: return "tab";
    case UIA_ComboBoxControlTypeId: return "combo box";
    default: return "control";
    }
}
std::optional<QString> readText(IUIAutomationElement *element) {
    constexpr UINT limit = 8192;
    BSTR text{};
    ComPtr<IUIAutomationValuePattern> value;
    ComPtr<IUIAutomationTextPattern> pattern;
    ComPtr<IUIAutomationTextRange> range;
    if (SUCCEEDED(element->GetCurrentPatternAs(UIA_TextPatternId, IID_PPV_ARGS(&pattern))) && pattern &&
        SUCCEEDED(pattern->get_DocumentRange(&range)) && range) {
        if (FAILED(range->GetText(limit+1, &text))) return {};
    } else if (SUCCEEDED(element->GetCurrentPatternAs(UIA_ValuePatternId, IID_PPV_ARGS(&value))) && value) {
        if (FAILED(value->get_CurrentValue(&text))) return {};
    } else return {};
    std::optional<QString> result;
    if (SysStringLen(text) <= limit) result = QString::fromWCharArray(text ? text : L"", SysStringLen(text));
    SysFreeString(text);
    return result;
}
}
namespace {
QString cachedText(IUIAutomationElement *element, PROPERTYID id) {
    VARIANT v{};
    QString value;
    if (SUCCEEDED(element->GetCachedPropertyValue(id, &v)) && v.vt == VT_BSTR && v.bstrVal)
        value = QString::fromWCharArray(v.bstrVal, qMin<UINT>(SysStringLen(v.bstrVal), 256));
    VariantClear(&v);
    return value;
}
QString cachedId(IUIAutomationElement *element) {
    VARIANT v{};
    QString result;
    if (SUCCEEDED(element->GetCachedPropertyValue(UIA_RuntimeIdPropertyId, &v)) && v.vt == (VT_ARRAY|VT_I4))
        result = idFrom(v.parray);
    VariantClear(&v);
    return result;
}
}
Tree readTree(const Target &target) {
    Apartment apartment;
    if (FAILED(apartment.result) || !target.current()) return {};
    ComPtr<IUIAutomation> api;
    if (FAILED(CoCreateInstance(__uuidof(CUIAutomation8), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&api)))) return {};
    ComPtr<IUIAutomation2> timed;
    if (SUCCEEDED(api.As(&timed))) {
        timed->put_ConnectionTimeout(500);
        timed->put_TransactionTimeout(1500);
    }
    ComPtr<IUIAutomationCacheRequest> cache;
    ComPtr<IUIAutomationCondition> view;
    if (FAILED(api->CreateCacheRequest(&cache)) || FAILED(api->get_ControlViewCondition(&view)) ||
        FAILED(cache->put_TreeFilter(view.Get())) || FAILED(cache->put_TreeScope(TreeScope_Subtree)) ||
        FAILED(cache->put_AutomationElementMode(AutomationElementMode_None))) return {};
    for (const PROPERTYID property : {UIA_ControlTypePropertyId, UIA_NamePropertyId, UIA_RuntimeIdPropertyId,
            UIA_AutomationIdPropertyId, UIA_ClassNamePropertyId, UIA_IsEnabledPropertyId, UIA_IsOffscreenPropertyId,
            UIA_BoundingRectanglePropertyId, UIA_IsPasswordPropertyId,
            UIA_SelectionItemIsSelectedPropertyId, UIA_ToggleToggleStatePropertyId}) {
        if (FAILED(cache->AddProperty(property))) return {};
    }
    ComPtr<IUIAutomationElement> root;
    if (FAILED(api->ElementFromHandleBuildCache(target.window, cache.Get(), &root)) || !root) return {};
    // One cross-process query; traverse the cached subtree iteratively, including offscreen descendants.
    Tree tree;
    QElapsedTimer elapsed;
    elapsed.start();
    std::deque<std::pair<ComPtr<IUIAutomationElement>, int>> pending;
    pending.emplace_back(root, 0);
    while (!pending.empty()) {
        if (elapsed.hasExpired(1500)) { tree.truncated = true; break; }
        if ((tree.nodes.size() % 128)==0 && !target.current()) return {};
        auto [element, parent] = std::move(pending.front());
        pending.pop_front();
        BOOL secret{}, offscreen{}, enabled{};
        int type{};
        RECT rect{};
        if (FAILED(element->get_CachedIsPassword(&secret)) || secret) continue;
        element->get_CachedControlType(&type);
        Node node;
        node.parent = parent;
        node.runtime = cachedId(element.Get());
        node.role = roleOf(type);
        if (node.option()) {
            VARIANT state{};
            const auto property=node.role=="radio" ? UIA_SelectionItemIsSelectedPropertyId : UIA_ToggleToggleStatePropertyId;
            if (SUCCEEDED(element->GetCachedPropertyValueEx(property,TRUE,&state))) {
                if (state.vt==VT_BOOL) node.checked=state.boolVal!=VARIANT_FALSE;
                if (state.vt==VT_I4 && (state.lVal==0 || state.lVal==1)) node.checked=state.lVal==1;
            }
            VariantClear(&state);
        }
        node.enabled = SUCCEEDED(element->get_CachedIsEnabled(&enabled)) && enabled;
        node.visible = SUCCEEDED(element->get_CachedIsOffscreen(&offscreen)) && !offscreen;
        if (SUCCEEDED(element->get_CachedBoundingRectangle(&rect))) {
            const auto clipped = target.area.intersected(QRect(rect.left,rect.top,rect.right-rect.left,rect.bottom-rect.top));
            node.bounds = clipped.translated(-target.area.topLeft());
        }
        if (node.role != "edit" && node.role != "document") node.name = cachedText(element.Get(), UIA_NamePropertyId);
        node.automationId = cachedText(element.Get(), UIA_AutomationIdPropertyId);
        node.className = cachedText(element.Get(), UIA_ClassNamePropertyId);
        tree.nodes.append(std::move(node));
        ComPtr<IUIAutomationElementArray> children;
        int count{};
        if (FAILED(element->GetCachedChildren(&children)) || !children || FAILED(children->get_Length(&count))) continue;
        for (int i=0; i<count; ++i) {
            if (tree.nodes.size()+pending.size() >= 4096) { tree.truncated=true; break; }
            ComPtr<IUIAutomationElement> child;
            if (SUCCEEDED(children->GetElement(i, &child)) && child) pending.emplace_back(child, int(tree.nodes.size()));
        }
    }
    return target.current() ? tree : Tree{};
}
// Chromium can host its document in a renderer process. Only accept a different
// process when UIA traces the element back to this exact HWND, never another window.
static bool hostedBy(IUIAutomation *api, IUIAutomationElement *element, HWND window) {
    ComPtr<IUIAutomationTreeWalker> walker;
    if (FAILED(api->get_RawViewWalker(&walker)) || !walker) return false;
    ComPtr<IUIAutomationElement> current = element;
    for (int depth=0; current && depth<48; ++depth) {
        UIA_HWND handle{};
        if (SUCCEEDED(current->get_CurrentNativeWindowHandle(&handle)) && handle)
            return GetAncestor(reinterpret_cast<HWND>(handle), GA_ROOT) == window;
        ComPtr<IUIAutomationElement> parent;
        if (FAILED(walker->GetParentElement(current.Get(), &parent))) return false;
        current = std::move(parent);
    }
    return false;
}
static Control inspectImpl(const Target &target, std::optional<QPoint> point, bool screen) {
    Apartment apartment;
    if (FAILED(apartment.result) || (!screen && !target.current(false))) return {};
    ComPtr<IUIAutomation> api;
    if (FAILED(CoCreateInstance(__uuidof(CUIAutomation8), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&api)))) return {};
    ComPtr<IUIAutomation2> timed;
    if (SUCCEEDED(api.As(&timed))) {
        timed->put_ConnectionTimeout(500);
        timed->put_TransactionTimeout(700);
    }
    ComPtr<IUIAutomationElement> element;
    if (point) {
        const auto pos = target.area.topLeft() + *point;
        POINT physical{pos.x(), pos.y()};
        if (!target.area.contains(pos) || GetAncestor(WindowFromPoint(physical), GA_ROOT) != target.window) return {};
        if (FAILED(api->ElementFromPoint(physical, &element))) return {};
    } else if (FAILED(api->GetFocusedElement(&element))) return {};
    if (!element) return {};
    Control result;
    BOOL secret{}, enabled{}, offscreen{}, focus{};
    int pid{}, type{};
    // UIA is incomplete in many applications. Only a positive password result is
    // authoritative here. Focus and window identity are independently checked
    // by the desktop driver before each input event.
    if (SUCCEEDED(element->get_CurrentIsPassword(&secret)) && secret) { result.blocked = true; return result; }
    if (FAILED(element->get_CurrentProcessId(&pid)) ||
        (DWORD(pid) != target.pid && !hostedBy(api.Get(), element.Get(), target.window))) return result;
    // Keep unknown UIA properties distinct from an explicitly disabled target.
    if (FAILED(element->get_CurrentIsEnabled(&enabled))) return result;
    if (!enabled) return point || screen ? Control::unavailable(QStringLiteral("键盘焦点控件被禁用")) : result;
    if (FAILED(element->get_CurrentIsOffscreen(&offscreen))) return result;
    if (offscreen) return point || screen ? Control::unavailable(QStringLiteral("键盘焦点控件在屏幕外")) : result;
    if (FAILED(element->get_CurrentHasKeyboardFocus(&focus)) || (!point && !focus) ||
        FAILED(element->get_CurrentControlType(&type))) return result;
    result.id = runtimeId(element.Get());
    result.role = roleOf(type);
    result.focused = focus;
    if (screen && point) {
        BOOL focusable{};
        if (result.role=="control" && SUCCEEDED(element->get_CurrentIsKeyboardFocusable(&focusable)))
            result.keyboardFocusable=focusable;
        ComPtr<IUIAutomationTreeWalker> walker;
        if (SUCCEEDED(api->get_RawViewWalker(&walker)) && walker) {
            ComPtr<IUIAutomationElement> child=element;
            for (int depth=0;depth<6;++depth) {
                ComPtr<IUIAutomationElement> parent;
                if (FAILED(walker->GetParentElement(child.Get(),&parent)) || !parent) break;
                const auto id=runtimeId(parent.Get());
                result.ancestors.append(id); // Preserve depth even when a provider omits a runtime id.
                RECT bounds{};
                if (!depth && result.role=="text" && SUCCEEDED(parent->get_CurrentBoundingRectangle(&bounds)))
                    result.parentBounds=QRect(bounds.left,bounds.top,bounds.right-bounds.left,bounds.bottom-bounds.top);
                UIA_HWND handle{};
                if (SUCCEEDED(parent->get_CurrentNativeWindowHandle(&handle)) && handle) break;
                child=std::move(parent);
            }
        }
    }
    if (screen) {
        RECT rect{};
        if (SUCCEEDED(element->get_CurrentBoundingRectangle(&rect)))
            result.screenBounds=QRect(rect.left,rect.top,rect.right-rect.left,rect.bottom-rect.top);
    }
    if (result.role == "edit" || result.role == "document") result.value = readText(element.Get());
    if (point) {
        if (result.role!="edit" && result.role!="document") {
            BSTR label{};
            if (SUCCEEDED(element->get_CurrentName(&label)) && label && SysStringLen(label)<=96)
                result.label=QString::fromWCharArray(label,SysStringLen(label)).trimmed();
            SysFreeString(label);
        }
        ComPtr<IUIAutomationTogglePattern> toggle;
        ToggleState state{};
        if (SUCCEEDED(element->GetCurrentPatternAs(UIA_TogglePatternId, IID_PPV_ARGS(&toggle))) && toggle &&
            SUCCEEDED(toggle->get_CurrentToggleState(&state))) result.toggle = int(state);
        ComPtr<IUIAutomationSelectionItemPattern> selection;
        BOOL selected{};
        if (SUCCEEDED(element->GetCurrentPatternAs(UIA_SelectionItemPatternId, IID_PPV_ARGS(&selection))) && selection &&
            SUCCEEDED(selection->get_CurrentIsSelected(&selected))) result.selected = bool(selected);
    }
    return result;
}
Control inspect(const Target &target,std::optional<QPoint> point) { return inspectImpl(target,point,false); }
Control inspectScreenPoint(HWND window,DWORD pid,QPoint point) {
    Target subject;
    subject.window=window;
    subject.pid=pid;
    subject.area=QRect(0,0,GetSystemMetrics(SM_CXSCREEN),GetSystemMetrics(SM_CYSCREEN));
    return inspectImpl(subject,point,true);
}
Control inspectKeyboardFocus(HWND window,DWORD pid) {
    Target subject;
    subject.window=window;
    subject.pid=pid;
    return inspectImpl(subject,{},true);
}
}
#else
namespace hug { Control inspectScreenPoint(HWND,DWORD,QPoint) { return {}; }
Control inspectKeyboardFocus(HWND,DWORD) { return {}; }
Tree readTree(const Target &) { return {}; }
Control inspect(const Target &, std::optional<QPoint>) { return {}; } }
#endif
