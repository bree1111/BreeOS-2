#include "memreport.h"
#include <Arduino.h>
#include <esp_heap_caps.h>

namespace {
constexpr int MARKS = 32, KEEP = 16, BLOCKS = 100;   // the first KEEP marks (startup) are never overwritten
struct Mark { char label[20]; uint32_t at, free, largest; } marks[MARKS];
int used = 0, next = KEEP;
struct Block { uint32_t region, ptr, size; bool used; } blocks[BLOCKS];
int count = 0;
uint32_t smallUsed = 0, smallCount = 0;

bool visit(walker_heap_into_t heap, walker_block_info_t b, void*) {
    if (b.size >= 2048 && count < BLOCKS) blocks[count++] = {(uint32_t)heap.start, (uint32_t)b.ptr, (uint32_t)b.size, b.used};
    else if (b.used) { smallUsed += b.size; smallCount++; }
    return true;
}
}  // namespace

namespace mem {
void mark(const char* label) {
    int i;
    if (used < KEEP) i = used++;
    else { i = next; next = next + 1 < MARKS ? next + 1 : KEEP; if (used < MARKS) used++; }
    strlcpy(marks[i].label, label, sizeof(marks[i].label));
    marks[i].at = millis();
    marks[i].free = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    marks[i].largest = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
}
void snapshot() {
    count = 0; smallUsed = smallCount = 0;
    heap_caps_walk(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT, visit, nullptr);
}
bool write(fs::FS& fs) {
    File f = fs.open("/memory.txt", FILE_WRITE);
    if (!f) return false;
    f.println("BreeOS memory report (bytes)");
    f.println("\n   time ms   free  largest  moment");
    for (int i = 0; i < used; i++) f.printf("%10u %6u %8u  %s\n", (unsigned)marks[i].at, (unsigned)marks[i].free, (unsigned)marks[i].largest, marks[i].label);
    f.println("\nBlocks of 2K and up\n  region    address    size");
    for (int i = 0; i < count; i++) f.printf("%08x  %08x  %6u  %s\n", (unsigned)blocks[i].region, (unsigned)blocks[i].ptr, (unsigned)blocks[i].size, blocks[i].used ? "used" : "FREE");
    f.printf("\nSmaller used blocks: %u, %u bytes\n", (unsigned)smallCount, (unsigned)smallUsed);
    f.close();
    return true;
}
}  // namespace mem
