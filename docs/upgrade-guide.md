# RE-UE4SS Upgrade Guide

This document provides detailed guidance for upgrading between versions of RE-UE4SS. Each section covers a specific version upgrade and describes breaking changes, deprecations, and the steps required to migrate your code successfully.

## Version 4.x to 5.x (TBD)

> **Released:** TBD 
> **Diff:** https://github.com/UE4SS-RE/RE-UE4SS/compare/v4.0.0...main

### Breaking Changes

#### FName Constructor Default Parameter Change

**What Changed:**  
Some functions in the `Helpers/String.hpp` header now throw a `std::range_error` exception if a string conversion fails due to a malformed string.

**Before (v3.x):**
N/A

**After (v4.x):**
N/A

**Migration Steps:**

If you're processing strings that are likely to be malformed, wrap your helper function calls in a try/catch block.

#### BoolProperty Type Name Change

**What Changed:**  
In Lua, `type()` now returns `"BoolProperty"` instead of `"ObjectProperty"` for a `BoolProperty`. Both kinds of property used the same name, so they shared a metatable, and one of them could be missing its own methods. ([UE4SS #????](https://github.com/UE4SS-RE/RE-UE4SS/pull/????))

**Before (v4.0.0):**

```lua
if Property:type() == "ObjectProperty" then
    -- Property is an ObjectProperty or a BoolProperty.
end
```

**After:**

```lua
if Property:type() == "ObjectProperty" then
    -- Property is an ObjectProperty.
elseif Property:type() == "BoolProperty" then
    -- Property is a BoolProperty.
end
```

**Migration Steps:**

If your mod compares `type()` with `"ObjectProperty"` to find a `BoolProperty`, compare it with `"BoolProperty"` instead. `Property:IsA(PropertyTypes.BoolProperty)` works in both versions.

## Reporting Migration Issues

If you encounter problems while upgrading, please:

1. Check the [open issues](https://github.com/UE4SS-RE/RE-UE4SS/issues) for similar reports
2. Create a new upgrade problem issue if your issue hasn't been reported
