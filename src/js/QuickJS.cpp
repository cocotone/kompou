// The single translation unit that compiles QuickJS (bundled with choc).
// Shared by the kompou CLI (definition evaluation) and the custom action host DLL.
#include "js/QuickJS.h"

#include <choc/javascript/choc_javascript_QuickJS.h>

#include <exception>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace kompou::js {

namespace {

namespace quickjs = choc::javascript::quickjs;

/// choc calls the registered functions with nothing between them and QuickJS's interpreter. A C++ exception from one
/// would skip the interpreter's cleanup: the values on its stack stay referenced, and JS_FreeRuntime stops at
/// `assert(list_empty(&rt->gc_obj_list))` (without asserts, they leak). Here it becomes a JavaScript Error instead, which
/// a script can catch and evaluateExpression() reports as choc::javascript::Error.
struct HostContext : quickjs::QuickJSContext {
    void registerFunction(const std::string& name, choc::javascript::Context::NativeFunction fn) override {
        auto global = takeValue(JS_GetGlobalObject(context));
        auto function = quickjs::JS_NewCFunctionMagic(context, callHostFunction, name.c_str(), 0,
                                                      quickjs::JS_CFUNC_generic_magic, int(registeredFunctions.size()));
        registeredFunctions.push_back(std::move(fn));
        quickjs::JS_SetPropertyStr(context, global.get(), name.c_str(), function);
    }

    static quickjs::JSValue callHostFunction(quickjs::JSContext* c, quickjs::JSValue, int argc, quickjs::JSValue* argv,
                                             int magic) {
        auto& self = *static_cast<HostContext*>(
            static_cast<quickjs::QuickJSContext*>(quickjs::JS_GetContextOpaque(c)));
        try {
            std::vector<choc::value::Value> args;
            args.reserve(size_t(argc));
            // The caller owns argv: a reference of our own for each, as converting one can throw (a getter).
            for (int i = 0; i < argc; ++i) args.push_back(self.takeValue(quickjs::JS_DupValue(c, argv[i])).toChocValue());
            return self.valueToJS(self.registeredFunctions[size_t(magic)]({args.data(), args.size()})).release();
        } catch (const std::exception& e) {
            // Not JS_ThrowInternalError: it cuts the message at 255 bytes.
            auto error = quickjs::JS_NewError(c);
            quickjs::JS_DefinePropertyValueStr(c, error, "message", self.stringToJS(e.what()).release(),
                                               JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE);
            return quickjs::JS_Throw(c, error);
        }
    }
};

} // namespace

choc::javascript::Context createContext() { return choc::javascript::Context(std::make_unique<HostContext>()); }

} // namespace kompou::js
