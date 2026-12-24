#include "Headers/Editor/CodeEditor/GlslIntellisense.hpp"
#include "Headers/Runtime/Renderer/PostShaders.hpp"

#include <algorithm>
#include <cctype>
#include <unordered_map>
#include <unordered_set>

namespace GlslIntellisense {
namespace {
    using ScriptIntellisense::Completion;
    using ScriptIntellisense::CompletionItem;
    using ScriptIntellisense::ItemKind;
    using ScriptIntellisense::SignatureHelp;

    bool IsIdentStart(const char c) { return std::isalpha(static_cast<unsigned char>(c)) != 0 || c == '_'; }
    bool IsIdentChar(const char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_'; }

    bool StartsWithNoCase(const std::string_view candidate, const std::string_view prefix) {
        if (candidate.size() < prefix.size()) return false;
        for (std::size_t i = 0; i < prefix.size(); ++i)
            if (std::tolower(static_cast<unsigned char>(candidate[i])) != std::tolower(static_cast<unsigned char>(prefix[i]))) return false;
        return true;
    }

    bool LessNoCase(const std::string& a, const std::string& b) {
        return std::ranges::lexicographical_compare(a, b, [](const char x, const char y) {
            return std::tolower(static_cast<unsigned char>(x)) < std::tolower(static_cast<unsigned char>(y));
        });
    }

    // Shown under the signature of every function that takes gen*Type.
    std::string WithTypeNote(const std::string& detail, std::string doc) {
        std::string note;
        if (detail.find("genType") != std::string::npos) note += "genType: float, vec2, vec3 or vec4.";
        if (detail.find("genIType") != std::string::npos) note += std::string(note.empty() ? "" : " ") + "genIType: int, ivec2, ivec3 or ivec4.";
        if (detail.find("genUType") != std::string::npos) note += std::string(note.empty() ? "" : " ") + "genUType: uint, uvec2, uvec3 or uvec4.";
        if (detail.find("genBType") != std::string::npos) note += std::string(note.empty() ? "" : " ") + "genBType: bool, bvec2, bvec3 or bvec4.";
        if (detail.find("vec ") != std::string::npos || detail.find("bvec ") != std::string::npos)
            note += std::string(note.empty() ? "" : " ") + "vec: vec2, vec3 or vec4 (bvec: the bool ones).";
        if (!note.empty()) doc += (doc.empty() ? "" : "\n") + note;
        return doc;
    }

    // ------------------------------------------------------------------
    // The file's own names
    // ------------------------------------------------------------------

    // The text with comments blanked to spaces (newlines kept), so offsets
    // stay the same. `inComment[i]`: byte i is inside a comment.
    struct CodeView {
        std::string code;
        std::vector<bool> inComment;
    };

    CodeView StripComments(const std::string_view text) {
        // inComment[k]: a cursor at offset k is inside a comment. Before a
        // comment's first character is outside it, so is just after "*/";
        // the end of a // line is inside.
        CodeView view{std::string(text), std::vector<bool>(text.size() + 1, false)};
        std::size_t i = 0;
        while (i < text.size()) {
            if (text[i] == '/' && i + 1 < text.size() && (text[i + 1] == '/' || text[i + 1] == '*')) {
                const bool line = text[i + 1] == '/';
                std::size_t stop;
                if (line) {
                    stop = text.find('\n', i);
                    if (stop == std::string_view::npos) stop = text.size();
                } else {
                    const std::size_t end = text.find("*/", i + 2);
                    stop = end == std::string_view::npos ? text.size() : end + 2;
                }
                for (std::size_t k = i; k < stop; ++k) if (text[k] != '\n') view.code[k] = ' ';
                for (std::size_t k = i + 1; k < stop; ++k) view.inComment[k] = true;
                if (line || stop == text.size()) view.inComment[stop] = true;
                i = stop;
            } else {
                ++i;
            }
        }
        return view;
    }

    struct Token {
        std::string_view text;
        int begin = 0;
    };

    std::vector<Token> Tokenize(const std::string& code) {
        std::vector<Token> tokens;
        std::size_t i = 0;
        while (i < code.size()) {
            const char c = code[i];
            if (std::isspace(static_cast<unsigned char>(c))) { ++i; continue; }
            // A preprocessor line is not declarations (its names come from ScanDefines).
            if (c == '#') {
                while (i < code.size() && code[i] != '\n') {
                    if (code[i] == '\\' && i + 1 < code.size() && code[i + 1] == '\n') ++i;
                    ++i;
                }
                continue;
            }
            const std::size_t start = i;
            if (IsIdentStart(c)) {
                while (i < code.size() && IsIdentChar(code[i])) ++i;
            } else if (std::isdigit(static_cast<unsigned char>(c)) || (c == '.' && i + 1 < code.size() && std::isdigit(static_cast<unsigned char>(code[i + 1])))) {
                while (i < code.size() && (IsIdentChar(code[i]) || code[i] == '.')) ++i;
            } else {
                ++i;
            }
            tokens.push_back({std::string_view(code).substr(start, i - start), static_cast<int>(start)});
        }
        return tokens;
    }

    const std::unordered_set<std::string_view>& TypeNames() {
        static const std::unordered_set<std::string_view> names = {
            "void", "bool", "int", "uint", "float", "double",
            "vec2", "vec3", "vec4", "ivec2", "ivec3", "ivec4", "uvec2", "uvec3", "uvec4",
            "bvec2", "bvec3", "bvec4", "dvec2", "dvec3", "dvec4",
            "mat2", "mat3", "mat4", "mat2x2", "mat2x3", "mat2x4", "mat3x2", "mat3x3", "mat3x4",
            "mat4x2", "mat4x3", "mat4x4", "sampler2D",
        };
        return names;
    }

    const std::unordered_set<std::string_view>& Qualifiers() {
        static const std::unordered_set<std::string_view> names = {
            "const", "uniform", "in", "out", "inout", "highp", "mediump", "lowp", "flat", "smooth", "noperspective", "precise",
        };
        return names;
    }

    struct Declaration {
        std::string name;
        ItemKind kind = ItemKind::Local;
        std::string detail;
        int nameBegin = -1; // offset of the name where it's declared
        // Usable in [scopeBegin, scopeEnd); the whole file at the top level.
        int scopeBegin = 0;
        int scopeEnd = 0;
    };

    std::string Collapsed(const std::string_view text) {
        std::string out;
        bool space = false;
        for (const char c : text) {
            if (std::isspace(static_cast<unsigned char>(c))) { space = !out.empty(); continue; }
            if (space && c != ')' && c != ',' && out.back() != '(') out += ' ';
            space = false;
            out += c;
        }
        return out;
    }

    void ScanDefines(const std::string& code, std::vector<Declaration>& out) {
        std::size_t lineStart = 0;
        while (lineStart < code.size()) {
            std::size_t lineEnd = code.find('\n', lineStart);
            if (lineEnd == std::string::npos) lineEnd = code.size();
            std::size_t i = lineStart;
            while (i < lineEnd && (code[i] == ' ' || code[i] == '\t')) ++i;
            if (i < lineEnd && code[i] == '#') {
                ++i;
                while (i < lineEnd && (code[i] == ' ' || code[i] == '\t')) ++i;
                if (code.compare(i, 6, "define") == 0 && i + 6 < lineEnd && !IsIdentChar(code[i + 6])) {
                    i += 6;
                    while (i < lineEnd && (code[i] == ' ' || code[i] == '\t')) ++i;
                    const std::size_t nameStart = i;
                    while (i < lineEnd && IsIdentChar(code[i])) ++i;
                    if (i > nameStart) {
                        Declaration define;
                        define.name = code.substr(nameStart, i - nameStart);
                        define.nameBegin = static_cast<int>(nameStart);
                        define.kind = ItemKind::Other;
                        define.detail = "#define " + Collapsed(std::string_view(code).substr(nameStart, lineEnd - nameStart));
                        // From its line on.
                        define.scopeBegin = static_cast<int>(lineEnd);
                        define.scopeEnd = static_cast<int>(code.size()) + 1;
                        out.push_back(std::move(define));
                    }
                }
            }
            lineStart = lineEnd + 1;
        }
    }

    std::vector<Declaration> ScanDeclarations(const std::string& code) {
        std::vector<Declaration> result;
        const int fileEnd = static_cast<int>(code.size()) + 1;
        const std::vector<Token> tokens = Tokenize(code);

        // Matching braces and parentheses by token index.
        std::vector<int> match(tokens.size(), -1);
        {
            std::vector<int> stack;
            for (int t = 0; t < static_cast<int>(tokens.size()); ++t) {
                const std::string_view s = tokens[t].text;
                if (s == "{" || s == "(") stack.push_back(t);
                else if ((s == "}" || s == ")") && !stack.empty()) {
                    match[stack.back()] = t;
                    match[t] = stack.back();
                    stack.pop_back();
                }
            }
        }
        const auto endOffset = [&](const int openToken) {
            return match[openToken] >= 0 ? tokens[match[openToken]].begin + 1 : fileEnd;
        };

        std::unordered_set<std::string> structTypes;
        std::vector<int> blocks; // token index of each enclosing '{'
        std::vector<int> parens; // enclosing '(' tokens
        int pendingBodyScopeFrom = -1; // a function's ')' token: its params live in the next '{'
        std::vector<std::size_t> pendingParams;

        const auto scopeNow = [&](Declaration& d) {
            if (blocks.empty()) { d.scopeBegin = 0; d.scopeEnd = fileEnd; return; }
            d.scopeBegin = tokens[blocks.back()].begin;
            d.scopeEnd = endOffset(blocks.back());
        };

        for (int t = 0; t < static_cast<int>(tokens.size()); ++t) {
            const std::string_view s = tokens[t].text;

            if (s == "{") {
                blocks.push_back(t);
                if (pendingBodyScopeFrom >= 0) {
                    for (const std::size_t p : pendingParams) {
                        result[p].scopeBegin = tokens[t].begin;
                        result[p].scopeEnd = endOffset(t);
                    }
                    pendingParams.clear();
                    pendingBodyScopeFrom = -1;
                }
                continue;
            }
            if (s == "}") { if (!blocks.empty()) blocks.pop_back(); continue; }
            if (s == "(") { parens.push_back(t); continue; }
            if (s == ")") { if (!parens.empty()) parens.pop_back(); continue; }
            if (s == ";" && pendingBodyScopeFrom >= 0) {
                // A prototype: its parameter names go nowhere.
                for (auto it = pendingParams.rbegin(); it != pendingParams.rend(); ++it) result.erase(result.begin() + static_cast<std::ptrdiff_t>(*it));
                pendingParams.clear();
                pendingBodyScopeFrom = -1;
                continue;
            }

            if (s == "struct" && t + 1 < static_cast<int>(tokens.size()) && IsIdentStart(tokens[t + 1].text[0])) {
                Declaration d;
                d.name = std::string(tokens[t + 1].text);
                d.nameBegin = tokens[t + 1].begin;
                d.kind = ItemKind::Type;
                d.detail = "struct " + d.name;
                scopeNow(d);
                structTypes.insert(d.name);
                result.push_back(std::move(d));
                ++t;
                continue;
            }

            // [qualifiers] TYPE name ...
            if (!IsIdentStart(s[0])) continue;
            const bool previousIsMember = t > 0 && tokens[t - 1].text == ".";
            if (previousIsMember) continue;

            int q = t;
            bool isUniform = false;
            while (q < static_cast<int>(tokens.size()) && Qualifiers().contains(tokens[q].text)) {
                if (tokens[q].text == "uniform") isUniform = true;
                ++q;
            }
            if (q >= static_cast<int>(tokens.size())) break;
            const std::string_view type = tokens[q].text;
            if (!TypeNames().contains(type) && !structTypes.contains(std::string(type))) { t = q; continue; }

            int n = q + 1;
            // An array type: float[3] a.
            if (n < static_cast<int>(tokens.size()) && tokens[n].text == "[") {
                while (n < static_cast<int>(tokens.size()) && tokens[n].text != "]") ++n;
                if (n < static_cast<int>(tokens.size())) ++n;
            }
            if (n >= static_cast<int>(tokens.size()) || !IsIdentStart(tokens[n].text[0]) || TypeNames().contains(tokens[n].text)) { t = q; continue; }

            const bool insideParens = !parens.empty();

            // A function: TYPE name ( ... ) at the top level.
            if (n + 1 < static_cast<int>(tokens.size()) && tokens[n + 1].text == "(" && blocks.empty() && !insideParens) {
                const int open = n + 1;
                const int close = match[open];
                Declaration d;
                d.name = std::string(tokens[n].text);
                d.nameBegin = tokens[n].begin;
                d.kind = ItemKind::Function;
                const int detailEnd = close >= 0 ? tokens[close].begin + 1 : static_cast<int>(code.size());
                d.detail = Collapsed(std::string_view(code).substr(tokens[t].begin, detailEnd - tokens[t].begin));
                d.scopeBegin = 0;
                d.scopeEnd = fileEnd;
                // Overloads: keep the first, the hints name it.
                if (std::ranges::none_of(result, [&](const Declaration& x) { return x.name == d.name && x.kind == ItemKind::Function; }))
                    result.push_back(std::move(d));

                // Its parameters, scoped to the body that follows.
                pendingParams.clear();
                pendingBodyScopeFrom = close;
                parens.push_back(open);
                t = open;
                continue;
            }

            // Variables: TYPE a [= ...], b [= ...];  (or one parameter).
            int k = n;
            while (k < static_cast<int>(tokens.size())) {
                if (!IsIdentStart(tokens[k].text[0])) break;
                Declaration d;
                d.name = std::string(tokens[k].text);
                d.nameBegin = tokens[k].begin;
                d.kind = isUniform ? ItemKind::Field : (insideParens && pendingBodyScopeFrom >= 0 ? ItemKind::Parameter : ItemKind::Local);
                d.detail = std::string(isUniform ? "uniform " : "") + std::string(type) + " " + d.name;
                scopeNow(d);
                // A local is usable from its declaration on.
                if (!blocks.empty() && d.kind == ItemKind::Local) d.scopeBegin = tokens[k].begin;
                if (d.kind == ItemKind::Parameter) pendingParams.push_back(result.size());
                result.push_back(std::move(d));

                // Skip to the next ',' or the end, past initializers.
                int depth = 0;
                ++k;
                while (k < static_cast<int>(tokens.size())) {
                    const std::string_view x = tokens[k].text;
                    if (x == "(" || x == "[" || x == "{") ++depth;
                    else if (x == ")" || x == "]" || x == "}") {
                        if (depth == 0) break;
                        --depth;
                    } else if (depth == 0 && (x == ";" || x == ",")) break;
                    ++k;
                }
                if (k >= static_cast<int>(tokens.size()) || tokens[k].text != ",") break;
                // A parameter list's comma starts a new parameter with its own type.
                if (insideParens) break;
                ++k;
            }
            t = std::max(t, k - 1);
        }

        ScanDefines(code, result);
        return result;
    }

    // ------------------------------------------------------------------
    // Tables
    // ------------------------------------------------------------------

    std::vector<KnownName> MakeFunctions() {
        struct Row { const char* name; const char* detail; const char* doc; };
        static const Row rows[] = {
            // Angles and trigonometry
            {"radians", "genType radians(genType degrees)", "Degrees to radians."},
            {"degrees", "genType degrees(genType radians)", "Radians to degrees."},
            {"sin", "genType sin(genType angle)", "Sine of an angle in radians."},
            {"cos", "genType cos(genType angle)", "Cosine of an angle in radians."},
            {"tan", "genType tan(genType angle)", "Tangent of an angle in radians."},
            {"asin", "genType asin(genType x)", "Arc sine, in radians (-pi/2 to pi/2). x must be -1 to 1."},
            {"acos", "genType acos(genType x)", "Arc cosine, in radians (0 to pi). x must be -1 to 1."},
            {"atan", "genType atan(genType y, genType x)", "Arc tangent of y / x in radians (-pi to pi), using the signs to pick the quadrant. atan(y_over_x) with one argument gives -pi/2 to pi/2."},
            {"sinh", "genType sinh(genType x)", "Hyperbolic sine."},
            {"cosh", "genType cosh(genType x)", "Hyperbolic cosine."},
            {"tanh", "genType tanh(genType x)", "Hyperbolic tangent."},
            {"asinh", "genType asinh(genType x)", "Inverse hyperbolic sine."},
            {"acosh", "genType acosh(genType x)", "Inverse hyperbolic cosine."},
            {"atanh", "genType atanh(genType x)", "Inverse hyperbolic tangent."},
            // Exponential
            {"pow", "genType pow(genType x, genType y)", "x raised to the power y. Undefined for x < 0, or x == 0 with y <= 0."},
            {"exp", "genType exp(genType x)", "e raised to the power x."},
            {"log", "genType log(genType x)", "Natural logarithm. Undefined for x <= 0."},
            {"exp2", "genType exp2(genType x)", "2 raised to the power x."},
            {"log2", "genType log2(genType x)", "Base 2 logarithm. Undefined for x <= 0."},
            {"sqrt", "genType sqrt(genType x)", "Square root. Undefined for x < 0."},
            {"inversesqrt", "genType inversesqrt(genType x)", "1 / sqrt(x). Undefined for x <= 0."},
            // Common
            {"abs", "genType abs(genType x)", "x without its sign. Also for genIType."},
            {"sign", "genType sign(genType x)", "1.0 if x > 0, 0.0 if x == 0, -1.0 if x < 0. Also for genIType."},
            {"floor", "genType floor(genType x)", "The nearest whole number at or below x."},
            {"trunc", "genType trunc(genType x)", "x with its fraction dropped (toward zero)."},
            {"round", "genType round(genType x)", "The nearest whole number (which way .5 goes is up to the GPU)."},
            {"roundEven", "genType roundEven(genType x)", "The nearest whole number; .5 goes to the even one."},
            {"ceil", "genType ceil(genType x)", "The nearest whole number at or above x."},
            {"fract", "genType fract(genType x)", "The fraction: x - floor(x), 0 to 1."},
            {"mod", "genType mod(genType x, genType y)", "x modulo y: x - y * floor(x / y). y may also be a float. Unlike C's %, the result takes y's sign."},
            {"modf", "genType modf(genType x, out genType i)", "Splits x: the whole part goes into i, the fraction is returned. Both keep x's sign."},
            {"min", "genType min(genType x, genType y)", "The smaller of x and y. y may be a float. Also for genIType and genUType."},
            {"max", "genType max(genType x, genType y)", "The larger of x and y. y may be a float. Also for genIType and genUType."},
            {"clamp", "genType clamp(genType x, genType minVal, genType maxVal)", "min(max(x, minVal), maxVal): x kept between minVal and maxVal. minVal and maxVal may be floats."},
            {"mix", "genType mix(genType x, genType y, genType a)", "Blends from x to y by a: x * (1 - a) + y * a. a may be a float, or a genBType to pick per component."},
            {"step", "genType step(genType edge, genType x)", "0.0 where x < edge, else 1.0. edge may be a float."},
            {"smoothstep", "genType smoothstep(genType edge0, genType edge1, genType x)", "0 at edge0, 1 at edge1, a smooth curve between (Hermite). edge0 and edge1 may be floats."},
            {"isnan", "genBType isnan(genType x)", "True where x is not a number."},
            {"isinf", "genBType isinf(genType x)", "True where x is infinite."},
            {"floatBitsToInt", "genIType floatBitsToInt(genType value)", "The float's bits, read as an int."},
            {"floatBitsToUint", "genUType floatBitsToUint(genType value)", "The float's bits, read as a uint."},
            {"intBitsToFloat", "genType intBitsToFloat(genIType value)", "An int's bits, read as a float."},
            {"uintBitsToFloat", "genType uintBitsToFloat(genUType value)", "A uint's bits, read as a float."},
            {"fma", "genType fma(genType a, genType b, genType c)", "a * b + c, in one step."},
            {"frexp", "genType frexp(genType x, out genIType exp)", "Splits x into a significand (returned, 0.5 to 1) and a power of two (exp)."},
            {"ldexp", "genType ldexp(genType x, genIType exp)", "x * 2^exp."},
            // Packing
            {"packUnorm2x16", "uint packUnorm2x16(vec2 v)", "Two 0..1 values packed into a uint, 16 bits each."},
            {"packSnorm2x16", "uint packSnorm2x16(vec2 v)", "Two -1..1 values packed into a uint, 16 bits each."},
            {"packUnorm4x8", "uint packUnorm4x8(vec4 v)", "Four 0..1 values packed into a uint, 8 bits each."},
            {"packSnorm4x8", "uint packSnorm4x8(vec4 v)", "Four -1..1 values packed into a uint, 8 bits each."},
            {"unpackUnorm2x16", "vec2 unpackUnorm2x16(uint p)", "The reverse of packUnorm2x16."},
            {"unpackSnorm2x16", "vec2 unpackSnorm2x16(uint p)", "The reverse of packSnorm2x16."},
            {"unpackUnorm4x8", "vec4 unpackUnorm4x8(uint p)", "The reverse of packUnorm4x8."},
            {"unpackSnorm4x8", "vec4 unpackSnorm4x8(uint p)", "The reverse of packSnorm4x8."},
            {"packHalf2x16", "uint packHalf2x16(vec2 v)", "Two floats as 16-bit halves in a uint."},
            {"unpackHalf2x16", "vec2 unpackHalf2x16(uint v)", "The reverse of packHalf2x16."},
            // Geometric
            {"length", "float length(genType x)", "The vector's length."},
            {"distance", "float distance(genType p0, genType p1)", "The distance between two points: length(p0 - p1)."},
            {"dot", "float dot(genType x, genType y)", "Dot product: the components multiplied and added up."},
            {"cross", "vec3 cross(vec3 x, vec3 y)", "Cross product: a vector at right angles to both."},
            {"normalize", "genType normalize(genType x)", "The vector made length 1, same direction."},
            {"faceforward", "genType faceforward(genType N, genType I, genType Nref)", "N if dot(Nref, I) < 0, else -N."},
            {"reflect", "genType reflect(genType I, genType N)", "I bounced off a surface with normal N (N should be normalized)."},
            {"refract", "genType refract(genType I, genType N, float eta)", "I bent through a surface with normal N; eta is the ratio of the refraction indices. I and N should be normalized."},
            // Matrices
            {"matrixCompMult", "mat matrixCompMult(mat x, mat y)", "Multiplies two matrices component by component (not a matrix product: use * for that)."},
            {"outerProduct", "mat outerProduct(vec c, vec r)", "The matrix c * r (column times row)."},
            {"transpose", "mat transpose(mat m)", "Rows become columns."},
            {"determinant", "float determinant(mat m)", "The square matrix's determinant."},
            {"inverse", "mat inverse(mat m)", "The square matrix's inverse."},
            // Vector comparisons
            {"lessThan", "bvec lessThan(vec x, vec y)", "x < y per component. Also for ivec and uvec."},
            {"lessThanEqual", "bvec lessThanEqual(vec x, vec y)", "x <= y per component."},
            {"greaterThan", "bvec greaterThan(vec x, vec y)", "x > y per component."},
            {"greaterThanEqual", "bvec greaterThanEqual(vec x, vec y)", "x >= y per component."},
            {"equal", "bvec equal(vec x, vec y)", "x == y per component."},
            {"notEqual", "bvec notEqual(vec x, vec y)", "x != y per component."},
            {"any", "bool any(bvec x)", "True if any component is true."},
            {"all", "bool all(bvec x)", "True if every component is true."},
            {"not", "bvec not(bvec x)", "Every component flipped."},
            // Integers
            {"uaddCarry", "genUType uaddCarry(genUType x, genUType y, out genUType carry)", "x + y; carry gets 1 where it overflowed."},
            {"usubBorrow", "genUType usubBorrow(genUType x, genUType y, out genUType borrow)", "x - y; borrow gets 1 where it went below zero."},
            {"umulExtended", "void umulExtended(genUType x, genUType y, out genUType msb, out genUType lsb)", "The 64-bit product of x and y, split in two."},
            {"imulExtended", "void imulExtended(genIType x, genIType y, out genIType msb, out genIType lsb)", "The 64-bit product of x and y, split in two."},
            {"bitfieldExtract", "genIType bitfieldExtract(genIType value, int offset, int bits)", "bits bits of value starting at offset."},
            {"bitfieldInsert", "genIType bitfieldInsert(genIType base, genIType insert, int offset, int bits)", "base with bits bits at offset replaced by insert's lowest bits."},
            {"bitfieldReverse", "genIType bitfieldReverse(genIType value)", "The bits in reverse order."},
            {"bitCount", "genIType bitCount(genIType value)", "How many bits are 1."},
            {"findLSB", "genIType findLSB(genIType value)", "The lowest 1 bit's number, -1 for 0."},
            {"findMSB", "genIType findMSB(genIType value)", "The highest 1 bit's number (for a negative int, the highest 0 bit), -1 if none."},
            // Textures
            {"texture", "vec4 texture(sampler2D sampler, vec2 uv)", "One colour out of a picture. uv: (0, 0) bottom left to (1, 1) top right. texture(uScene, vUV) is the pixel being drawn. An optional third argument (float bias) picks a blurrier mip level."},
            {"textureLod", "vec4 textureLod(sampler2D sampler, vec2 uv, float lod)", "texture() at a chosen mip level."},
            {"textureOffset", "vec4 textureOffset(sampler2D sampler, vec2 uv, ivec2 offset)", "texture() a whole number of pixels away. offset must be a constant."},
            {"textureLodOffset", "vec4 textureLodOffset(sampler2D sampler, vec2 uv, float lod, ivec2 offset)", "textureLod() a whole number of pixels away."},
            {"textureGrad", "vec4 textureGrad(sampler2D sampler, vec2 uv, vec2 dPdx, vec2 dPdy)", "texture() with the change of uv per pixel given."},
            {"textureGradOffset", "vec4 textureGradOffset(sampler2D sampler, vec2 uv, vec2 dPdx, vec2 dPdy, ivec2 offset)", "textureGrad() a whole number of pixels away."},
            {"textureProj", "vec4 textureProj(sampler2D sampler, vec3 uvq)", "texture() at uvq.xy / uvq.z."},
            {"textureGather", "vec4 textureGather(sampler2D sampler, vec2 uv, int comp)", "One channel (comp: 0 = red ... 3 = alpha, default 0) of the four pixels around uv."},
            {"textureGatherOffset", "vec4 textureGatherOffset(sampler2D sampler, vec2 uv, ivec2 offset, int comp)", "textureGather() a whole number of pixels away."},
            {"texelFetch", "vec4 texelFetch(sampler2D sampler, ivec2 pixel, int lod)", "One pixel by its whole-number position, no filtering. pixel (0, 0) is the bottom left; lod is usually 0."},
            {"texelFetchOffset", "vec4 texelFetchOffset(sampler2D sampler, ivec2 pixel, int lod, ivec2 offset)", "texelFetch() a whole number of pixels away."},
            {"textureSize", "ivec2 textureSize(sampler2D sampler, int lod)", "The picture's size in pixels at mip level lod (use 0). textureSize(uScene, 0) equals uResolution."},
            {"textureQueryLod", "vec2 textureQueryLod(sampler2D sampler, vec2 uv)", "The mip level texture() would use at uv."},
            {"textureQueryLevels", "int textureQueryLevels(sampler2D sampler)", "How many mip levels the picture has."},
            // Derivatives
            {"dFdx", "genType dFdx(genType p)", "How much p changes from this pixel to the next one to the right."},
            {"dFdy", "genType dFdy(genType p)", "How much p changes from this pixel to the next one up."},
            {"fwidth", "genType fwidth(genType p)", "abs(dFdx(p)) + abs(dFdy(p)): how fast p changes per pixel. Handy for smooth edges."},
            {"dFdxFine", "genType dFdxFine(genType p)", "dFdx() measured per pixel."},
            {"dFdyFine", "genType dFdyFine(genType p)", "dFdy() measured per pixel."},
            {"dFdxCoarse", "genType dFdxCoarse(genType p)", "dFdx() measured per 2x2 block (faster, rougher)."},
            {"dFdyCoarse", "genType dFdyCoarse(genType p)", "dFdy() measured per 2x2 block (faster, rougher)."},
            {"fwidthFine", "genType fwidthFine(genType p)", "fwidth() measured per pixel."},
            {"fwidthCoarse", "genType fwidthCoarse(genType p)", "fwidth() measured per 2x2 block."},
        };

        std::vector<KnownName> names;
        for (const Row& row : rows) names.push_back({row.name, ItemKind::EngineFunction, row.detail, WithTypeNote(row.detail, row.doc)});
        return names;
    }

    std::vector<KnownName> MakeEngineNames() {
        // Keep in step with Shaders/Post/PostHeader.fs.glsl and
        // PostShaders::BuiltInNames().
        return {
            {"vUV", ItemKind::Global, "in vec2 vUV", "This pixel's place on screen, 0 to 1. (0, 0) is the bottom left."},
            {"FragColor", ItemKind::Global, "out vec4 FragColor", "Write the pixel's colour here (red, green, blue, alpha; 0 to 1)."},
            {"uScene", ItemKind::Global, "uniform sampler2D uScene", "The picture so far. With several shaders: the one before's result. Read it with texture(uScene, vUV)."},
            {"uDepth", ItemKind::Global, "uniform sampler2D uDepth", "The depth buffer (reverse Z: 1 = near, 0 = far). SceneDepth / LinearDepth read it for you."},
            {"uResolution", ItemKind::Global, "uniform vec2 uResolution", "The picture's size in pixels. 1.0 / uResolution is one pixel in uv."},
            {"uTime", ItemKind::Global, "uniform float uTime", "Seconds the game has run (real seconds in the editor)."},
            {"uDeltaTime", ItemKind::Global, "uniform float uDeltaTime", "Seconds since the last frame."},
            {"uCameraPosition", ItemKind::Global, "uniform vec3 uCameraPosition", "The camera's position in the world."},
            {"uCameraForward", ItemKind::Global, "uniform vec3 uCameraForward", "The direction the camera looks, length 1."},
            {"uFov", ItemKind::Global, "uniform float uFov", "The vertical field of view, in degrees."},
            {"uView", ItemKind::Global, "uniform mat4 uView", "World to camera space."},
            {"uProjection", ItemKind::Global, "uniform mat4 uProjection", "Camera space to clip space."},
            {"uInverseView", ItemKind::Global, "uniform mat4 uInverseView", "Camera to world space."},
            {"uInverseProjection", ItemKind::Global, "uniform mat4 uInverseProjection", "Clip space to camera space."},
            {"SceneDepth", ItemKind::Function, "float SceneDepth(vec2 uv)", "The depth buffer at uv (reverse Z: 1 = near, 0 = far)."},
            {"LinearDepth", ItemKind::Function, "float LinearDepth(vec2 uv)", "The distance from the camera to the surface at uv, in world units."},
            {"ViewPosition", ItemKind::Function, "vec3 ViewPosition(vec2 uv)", "The surface at uv, in camera space."},
            {"WorldPosition", ItemKind::Function, "vec3 WorldPosition(vec2 uv)", "The surface at uv, in the world."},
            {"SurfaceMask", ItemKind::Function, "int SurfaceMask(vec2 uv)", "The Shader Mask (0-255) of what's drawn at uv: set on walls, floors and entities in the inspector (Information) or with .shaderMask in Lua. 0 = none, also the sky."},
            {"uMask", ItemKind::Global, "uniform sampler2D uMask", "The shader mask picture (Shader Mask / 255 in red). SurfaceMask reads it for you."},
            {"gl_FragCoord", ItemKind::Global, "in vec4 gl_FragCoord", "This pixel's window position: .xy in pixels (pixel centres at .5), (0, 0) at the bottom left."},
            {"gl_FragDepth", ItemKind::Global, "out float gl_FragDepth", "GLSL's own depth output. Post shaders don't write depth, so it has no effect here."},
        };
    }

    std::vector<KnownName> MakeVertexEngineNames() {
        // Keep in step with the vertex hook in Shaders/Rendering/Rendering.vs.glsl
        // and PostShaders::BuiltInNames(ShaderKind::Vertex).
        return {
            {"Vertex", ItemKind::Function, "void Vertex(inout VertexData v)", "Your function: the engine calls it for every corner of every wall, flat, sprite and model. Change v to move the corner."},
            {"VertexData", ItemKind::Global, "struct VertexData", "position (vec3), normal (vec3), uv (vec2), color (vec4), kind (int), state (int), ceiling (bool)."},
            {"VERTEX_WALL", ItemKind::Global, "#define VERTEX_WALL 0", "v.kind of a wall piece."},
            {"VERTEX_FLAT", ItemKind::Global, "#define VERTEX_FLAT 1", "v.kind of a floor or ceiling (v.ceiling tells which)."},
            {"VERTEX_SPRITE", ItemKind::Global, "#define VERTEX_SPRITE 2", "v.kind of a sprite, particle or stain."},
            {"VERTEX_MODEL", ItemKind::Global, "#define VERTEX_MODEL 3", "v.kind of a 3D model."},
            {"uTime", ItemKind::Global, "uniform float uTime", "Seconds the game has run (real seconds in the editor)."},
            {"uDeltaTime", ItemKind::Global, "uniform float uDeltaTime", "Seconds since the last frame."},
            {"uCameraWorldPos", ItemKind::Global, "uniform vec3 uCameraWorldPos", "The camera's position in the world."},
            {"uView", ItemKind::Global, "uniform mat4 uView", "World to camera space."},
            {"uProjection", ItemKind::Global, "uniform mat4 uProjection", "Camera space to clip space."},
            {"uViewportSize", ItemKind::Global, "uniform vec2 uViewportSize", "The view's size in pixels."},
            {"gl_VertexID", ItemKind::Global, "in int gl_VertexID", "Which corner of its shape this is (walls 0-5, flats 0-2, sprites 0-3)."},
            {"gl_InstanceID", ItemKind::Global, "in int gl_InstanceID", "Which wall, triangle, sprite or model of the draw this is."},
        };
    }

    std::vector<KnownName> MakeKeywords() {
        std::vector<KnownName> names;
        static const char* const keywords[] = {
            "const", "uniform", "in", "out", "inout", "if", "else", "for", "while", "do", "break", "continue",
            "return", "discard", "struct", "switch", "case", "default", "true", "false",
            "precision", "highp", "mediump", "lowp", "flat", "smooth", "noperspective", "invariant", "precise",
        };
        for (const char* keyword : keywords) {
            std::string doc;
            const std::string_view k = keyword;
            if (k == "discard") doc = "Throws this pixel away: nothing is written for it.";
            else if (k == "uniform") doc = "A value set from outside: float, int, bool, vec2, vec3 or vec4, at the top of the file. Start it with \"= value\"; change it from Lua with Renderer.SetShaderParam. A post shader can also read images: uniform sampler2D noise = \"Textures/Noise.png\"; (pixel-exact, (0, 0) at the bottom left).";
            else if (k == "const") doc = "A value that never changes.";
            else if (k == "inout") doc = "A function parameter that is read and written back.";
            else if (k == "out") doc = "A function parameter that is written back to the caller.";
            names.push_back({keyword, ItemKind::Keyword, "", doc});
        }

        struct TypeRow { const char* name; const char* doc; };
        static const TypeRow types[] = {
            {"void", "No value: a function that returns nothing."},
            {"bool", "true or false."}, {"int", "A whole number."}, {"uint", "A whole number, 0 or more."},
            {"float", "A number with a fraction."}, {"double", "A float with more precision (slower)."},
            {"vec2", "Two floats (.x .y, also .r .g / .s .t)."}, {"vec3", "Three floats (.xyz or .rgb)."}, {"vec4", "Four floats (.xyzw or .rgba)."},
            {"ivec2", "Two ints."}, {"ivec3", "Three ints."}, {"ivec4", "Four ints."},
            {"uvec2", "Two uints."}, {"uvec3", "Three uints."}, {"uvec4", "Four uints."},
            {"bvec2", "Two bools."}, {"bvec3", "Three bools."}, {"bvec4", "Four bools."},
            {"dvec2", "Two doubles."}, {"dvec3", "Three doubles."}, {"dvec4", "Four doubles."},
            {"mat2", "A 2x2 matrix."}, {"mat3", "A 3x3 matrix."}, {"mat4", "A 4x4 matrix."},
            {"mat2x3", "2 columns, 3 rows."}, {"mat2x4", "2 columns, 4 rows."}, {"mat3x2", "3 columns, 2 rows."},
            {"mat3x4", "3 columns, 4 rows."}, {"mat4x2", "4 columns, 2 rows."}, {"mat4x3", "4 columns, 3 rows."},
            {"sampler2D", "A picture to read with texture(). Post shaders get uScene and uDepth; they can't declare their own."},
        };
        for (const TypeRow& type : types) names.push_back({type.name, ItemKind::Type, "", type.doc});
        return names;
    }

    std::vector<KnownName> MakeDirectives() {
        return {
            {"define", ItemKind::Keyword, "#define NAME value", "Replaces NAME with value everywhere after this line. #define NAME(a, b) (...) takes arguments."},
            {"undef", ItemKind::Keyword, "#undef NAME", "Forgets a #define."},
            {"if", ItemKind::Keyword, "#if expression", "Keeps the lines up to #else / #elif / #endif only if expression isn't 0. defined(NAME) tells whether NAME is #defined."},
            {"ifdef", ItemKind::Keyword, "#ifdef NAME", "Keeps the lines up to #else / #endif only if NAME is #defined."},
            {"ifndef", ItemKind::Keyword, "#ifndef NAME", "Keeps the lines up to #else / #endif only if NAME is not #defined."},
            {"elif", ItemKind::Keyword, "#elif expression", "Else if, in an #if block."},
            {"else", ItemKind::Keyword, "#else", "The other lines of an #if / #ifdef block."},
            {"endif", ItemKind::Keyword, "#endif", "Ends an #if / #ifdef / #ifndef block."},
            {"error", ItemKind::Keyword, "#error message", "Stops the compile with message."},
            {"pragma", ItemKind::Keyword, "#pragma ...", "A hint to the compiler, such as #pragma optimize(off)."},
            {"extension", ItemKind::Keyword, "#extension name : behavior", "Turns on a GLSL extension (behavior: require, enable, warn or disable)."},
            {"line", ItemKind::Keyword, "#line number", "Renumbers the following lines in error messages."},
        };
    }

    CompletionItem ToItem(const KnownName& known) {
        return {known.name, known.kind, known.detail, known.doc};
    }

    const KnownName* FindKnownFunction(const std::string_view name) {
        static const std::unordered_map<std::string_view, const KnownName*> index = [] {
            std::unordered_map<std::string_view, const KnownName*> map;
            for (const KnownName& known : BuiltInFunctions()) map.emplace(known.name, &known);
            for (const KnownName& known : EngineNames())
                if (known.kind == ItemKind::Function) map.emplace(known.name, &known);
            return map;
        }();
        const auto it = index.find(name);
        return it == index.end() ? nullptr : it->second;
    }
}

const std::vector<KnownName>& BuiltInFunctions() {
    static const std::vector<KnownName> names = MakeFunctions();
    return names;
}

const std::vector<KnownName>& EngineNames() {
    static const std::vector<KnownName> names = MakeEngineNames();
    return names;
}

const std::vector<KnownName>& VertexEngineNames() {
    static const std::vector<KnownName> names = MakeVertexEngineNames();
    return names;
}

const std::vector<KnownName>& Keywords() {
    static const std::vector<KnownName> names = MakeKeywords();
    return names;
}

const std::vector<KnownName>& Directives() {
    static const std::vector<KnownName> names = MakeDirectives();
    return names;
}

Completion Complete(const std::string_view text, int cursor, const bool manual) {
    Completion none;
    cursor = std::clamp(cursor, 0, static_cast<int>(text.size()));

    const CodeView view = StripComments(text);
    if (view.inComment[cursor]) return none;

    int wordBegin = cursor;
    while (wordBegin > 0 && IsIdentChar(text[wordBegin - 1])) --wordBegin;
    const std::string_view word = text.substr(wordBegin, cursor - wordBegin);
    if (!word.empty() && std::isdigit(static_cast<unsigned char>(word[0]))) return none;

    // The rest of the word after the cursor isn't typed over.
    if (cursor < static_cast<int>(text.size()) && IsIdentChar(text[cursor]) && !manual) return none;

    // What comes before the word on its line.
    int lineBegin = wordBegin;
    while (lineBegin > 0 && text[lineBegin - 1] != '\n') --lineBegin;
    std::string_view before = text.substr(lineBegin, wordBegin - lineBegin);
    while (!before.empty() && (before.back() == ' ' || before.back() == '\t')) before.remove_suffix(1);
    std::string_view lead = before;
    while (!lead.empty() && (lead.front() == ' ' || lead.front() == '\t')) lead.remove_prefix(1);

    // Swizzles and struct members: no list.
    if (!before.empty() && before.back() == '.') return none;

    Completion completion;
    completion.replaceBegin = wordBegin;

    // "#" then the directive.
    if (lead == "#") {
        completion.scoped = true;
        for (const KnownName& directive : Directives())
            if (StartsWithNoCase(directive.name, word) && directive.name != word) completion.items.push_back(ToItem(directive));
        return completion;
    }

    if (!manual && word.size() < 2) return none;

    std::unordered_set<std::string> seen;
    const auto add = [&](CompletionItem item) {
        if (item.text == word || !StartsWithNoCase(item.text, word) || !seen.insert(item.text).second) return;
        completion.items.push_back(std::move(item));
    };
    const auto addSorted = [&](std::vector<CompletionItem> items) {
        std::ranges::stable_sort(items, [](const CompletionItem& a, const CompletionItem& b) { return LessNoCase(a.text, b.text); });
        for (CompletionItem& item : items) add(std::move(item));
    };

    // The file's own names in scope at the cursor, then the engine's, then GLSL's.
    std::vector<CompletionItem> own;
    for (const Declaration& d : ScanDeclarations(view.code)) {
        if (cursor < d.scopeBegin || cursor >= d.scopeEnd) continue;
        // The word being typed is not a declaration of itself.
        if (d.nameBegin == wordBegin) continue;
        own.push_back({d.name, d.kind, d.detail, {}});
    }
    addSorted(std::move(own));

    std::vector<CompletionItem> engine;
    const bool vertexShader = PostShaders::KindOf(text) == PostShaders::ShaderKind::Vertex;
    for (const KnownName& known : vertexShader ? VertexEngineNames() : EngineNames()) engine.push_back(ToItem(known));
    addSorted(std::move(engine));

    std::vector<CompletionItem> glsl;
    for (const KnownName& known : BuiltInFunctions()) glsl.push_back(ToItem(known));
    for (const KnownName& known : Keywords()) glsl.push_back(ToItem(known));
    addSorted(std::move(glsl));

    return completion;
}

std::optional<SignatureHelp> GetSignatureHelp(const std::string_view text, int cursor) {
    cursor = std::clamp(cursor, 0, static_cast<int>(text.size()));
    const CodeView view = StripComments(text);
    const std::string& code = view.code;

    // Back to the '(' of the call the cursor sits in.
    int depth = 0;
    int commas = 0;
    int open = -1;
    for (int i = cursor - 1; i >= 0; --i) {
        const char c = code[i];
        if (c == ')' || c == ']') ++depth;
        else if (c == '(' || c == '[') {
            if (depth == 0) {
                if (c == '[') return std::nullopt;
                open = i;
                break;
            }
            --depth;
        } else if (depth == 0 && c == ',') ++commas;
        else if (c == ';' || c == '{' || c == '}') return std::nullopt;
    }
    if (open < 0) return std::nullopt;

    int nameEnd = open;
    while (nameEnd > 0 && (code[nameEnd - 1] == ' ' || code[nameEnd - 1] == '\t')) --nameEnd;
    int nameBegin = nameEnd;
    while (nameBegin > 0 && IsIdentChar(code[nameBegin - 1])) --nameBegin;
    if (nameBegin == nameEnd) return std::nullopt;
    const std::string_view name = std::string_view(code).substr(nameBegin, nameEnd - nameBegin);

    SignatureHelp help;
    if (const KnownName* known = FindKnownFunction(name)) {
        help.label = known->detail;
        help.doc = known->doc;
    } else {
        // The file's own function (not the one being declared right here).
        for (const Declaration& d : ScanDeclarations(code)) {
            if (d.kind != ItemKind::Function || d.name != name) continue;
            help.label = d.detail;
            break;
        }
    }
    if (help.label.empty()) return std::nullopt;

    // The parameters' places in the label.
    const std::size_t labelOpen = help.label.find('(');
    const std::size_t labelClose = help.label.rfind(')');
    if (labelOpen != std::string::npos && labelClose != std::string::npos && labelClose > labelOpen + 1) {
        std::size_t start = labelOpen + 1;
        for (std::size_t i = start; i <= labelClose; ++i) {
            if (i == labelClose || help.label[i] == ',') {
                std::size_t b = start, e = i;
                while (b < e && help.label[b] == ' ') ++b;
                while (e > b && help.label[e - 1] == ' ') --e;
                if (e > b) help.paramRanges.emplace_back(static_cast<int>(b), static_cast<int>(e));
                start = i + 1;
            }
        }
    }
    help.activeParam = help.paramRanges.empty() ? -1 : std::min(commas, static_cast<int>(help.paramRanges.size()) - 1);
    return help;
}
}
