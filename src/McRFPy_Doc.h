#ifndef MCRFPY_DOC_H
#define MCRFPY_DOC_H

// Section builders for documentation
#define MCRF_SIG(params, ret) params " -> " ret "\n\n"
#define MCRF_DESC(text) text "\n\n"
#define MCRF_ARGS_START "Args:\n"
#define MCRF_ARG(name, desc) "    " name ": " desc "\n"
#define MCRF_RETURNS(text) "\nReturns:\n    " text "\n"
#define MCRF_RAISES(exc, desc) "\nRaises:\n    " exc ": " desc "\n"
#define MCRF_NOTE(text) "\nNote:\n    " text "\n"

// Constructor keywords every drawable takes, written once (#827): a class doc's
// "Keyword Args:" section uses these instead of re-wording them.
#define MCRF_KWARG_PARENT \
    "    parent (Frame | Scene | Grid): Appended to its children when constructed. Default: None\n"

// Link to external documentation
// Format: MCRF_LINK("docs/file.md", "Link Text")
// Parsers detect this pattern and format per output type
#define MCRF_LINK(ref, text) "\nSee also: " text " (" ref ")\n"

// Main documentation macros
// name: stringified method name; sig: MCRF_SIG(...); desc: MCRF_DESC(...);
// remaining sections (MCRF_ARGS_START, MCRF_ARG, MCRF_RETURNS, etc.) go in __VA_ARGS__
// as adjacent string literals with NO commas between them.
#define MCRF_METHOD_DOC(name, sig, desc, ...) \
    name sig desc __VA_ARGS__

#define MCRF_FUNCTION(name, ...) \
    MCRF_METHOD_DOC(#name, __VA_ARGS__)

#define MCRF_METHOD(cls, name, ...) \
    MCRF_METHOD_DOC(#name, __VA_ARGS__)

#define MCRF_PROPERTY(name, desc) \
    desc

#endif // MCRFPY_DOC_H
