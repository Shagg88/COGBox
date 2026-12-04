// Layer 2 (Unreal Engine 3): reading the engine's objects in guest memory - names, classes, properties - for code that
// works with them by name (layer 3's mod chapters and content packages). From KiltedKernel's Gears 3 port
// (runtime/ue3/reflection.cpp there), found on Gears 3 memory dumps. Our code (MIT).
//   FNameEntry  {u32 Index (= n * 2), u32 HashNext, char Name[]}; GNames = array of entry pointers
//   UObject     +0 vtable, +8 ObjectFlags (64-bit; low word +12), +32 ObjectInternalInteger (its GObjObjects slot),
//               +40 Outer, +44 Name (index, number), +52 Class
//   UStruct     +64 super struct, +68 first child (UField; UField +60 Next)
//   UProperty   +64 ArrayDim, +68 ElementSize, +84 Offset; UBoolProperty +104 BitMask
// Every read is checked (an address that isn't committed reads as 0); safe from any thread.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace ue3::obj {

// Finds GNames and GObjObjects: from the engine's two globals (`names_var`, `objects_var`: TArray {data, count, max},
// per game version), else by searching memory. Call from a worker thread until it returns true (cheap to retry).
bool Init(uint32_t names_var, uint32_t objects_var);
bool Ready();

uint32_t Read32(uint32_t address);  // big-endian guest word; 0 when unreadable
float ReadFloat(uint32_t address);
bool Readable(uint32_t address, uint32_t size);
bool Write32(uint32_t address, uint32_t value);
bool Write8(uint32_t address, uint8_t value);

std::string Name(uint32_t index);
std::string ObjectName(uint32_t object);              // "Name" or "Name_<n>"
uint32_t ClassOf(uint32_t object);
bool IsLive(uint32_t object);                         // still in the object table (not freed / reused)
uint32_t FindClass(const char* name);                 // the UClass object
// 0.6.2 (0.6.1 review of #277): FindClass over table slots [first, first + count) only - for a class that may not be
// loaded yet, so a caller polling for it spreads each pass over several frames instead of scanning all ~168,000
// objects per miss. A hit is cached like FindClass's. *total = the table's slot count now.
uint32_t FindClassRange(const char* name, uint32_t first, uint32_t count, uint32_t* total);
bool IsA(uint32_t object, uint32_t cls);              // object's class is cls or derives from it
bool ClassIsA(uint32_t cls, uint32_t base);       // 0.6.3: the UClass `cls` is `base` or derives from it (a class value, e.g. GameReplicationInfo.GameClass)
uint32_t FindObject(const char* name);                // the first object of that name (Default__X included)
std::vector<uint32_t> FindInstancesOf(uint32_t cls);  // every non-default instance of cls or a subclass
std::vector<uint32_t> FindInstancesOfWithDefaults(uint32_t cls);  // the same, the class defaults (Default__) included
// The same over table slots [first, first + count) only, so a caller can spread a scan over several frames (0.4.6
// Gears 3 menu freeze: a full scan per call stalled the game thread). *total = the table's slot count now.
std::vector<uint32_t> FindInstancesOfRange(uint32_t cls, uint32_t first, uint32_t count, uint32_t* total);
std::vector<uint32_t> AllObjects();                   // every object in GObjObjects
int PropertyOffset(uint32_t cls, const char* property);  // -1 when not found
// GitHub #556 (the shared fps_probe state dump): every property object of `cls` and its parents, the class's own first.
std::vector<uint32_t> PropertiesOf(uint32_t cls);
int PropertySize(uint32_t cls, const char* property);    // ElementSize, -1 when not found
int PropertyArrayDim(uint32_t cls, const char* property);  // static array length (1 = not an array), -1 when not found
uint32_t BoolMask(uint32_t cls, const char* property);   // 0 for any other property type
std::string PropertyType(uint32_t cls, const char* property);   // "IntProperty", "FloatProperty"...; "" when not found
// SDK patch 143 (wheel weapon cycling): the first ByteProperty of `cls` (or a parent) whose enum has a name containing
// `want` - its offset (-1 when none), and optionally its name and the enum's names in value order.
int FindEnumProperty(uint32_t cls, const char* want, std::string* property, std::vector<std::string>* names);

}  // namespace ue3::obj
