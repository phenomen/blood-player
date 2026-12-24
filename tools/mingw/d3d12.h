// Stands in front of mingw-w64's d3d12.h in Windows cross-builds. The Windows SDK's C macros return structs
// through a second argument; mingw-w64's take none. This gives the UI's Direct3D code the SDK's shape.
#include_next <d3d12.h>
#ifdef COBJMACROS
#undef ID3D12DescriptorHeap_GetCPUDescriptorHandleForHeapStart
#undef ID3D12DescriptorHeap_GetGPUDescriptorHandleForHeapStart
#define ID3D12DescriptorHeap_GetCPUDescriptorHandleForHeapStart(This, out) ((This)->lpVtbl->GetCPUDescriptorHandleForHeapStart((This), (out)))
#define ID3D12DescriptorHeap_GetGPUDescriptorHandleForHeapStart(This, out) ((This)->lpVtbl->GetGPUDescriptorHandleForHeapStart((This), (out)))
#endif
