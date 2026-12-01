/* SPDX-License-Identifier: MIT */
#define COBJMACROS
#define WIDL_C_INLINE_WRAPPERS
#define INITGUID
#include <d3d12.h>
#include <dxgi1_6.h>
#include <stdint.h>

/* Some MinGW versions lower the fixture's aggregate initialization to memset. */
void *memset(void *destination, int value, size_t size)
{
    volatile unsigned char *bytes = destination;
    for (size_t i = 0; i < size; ++i)
        bytes[i] = (unsigned char)value;
    return destination;
}

static int root_signatures(ID3D12Device *device)
{
    const D3D12_ROOT_SIGNATURE_DESC desc = {0};
    const D3D12_VERSIONED_ROOT_SIGNATURE_DESC versioned = {
        D3D_ROOT_SIGNATURE_VERSION_1_0, {.Desc_1_0 = {0}}
    };
    ID3DBlob *blob = NULL, *errors = NULL;
    if (D3D12SerializeRootSignature(&desc, D3D_ROOT_SIGNATURE_VERSION_1_0, &blob, &errors) != S_OK ||
        !blob || errors || ID3D10Blob_GetBufferSize(blob) <= 32)
        return 20;
    ID3D10Blob_Release(blob);
    blob = NULL;
    if (D3D12SerializeVersionedRootSignature(&versioned, &blob, &errors) != S_OK ||
        !blob || errors || ID3D10Blob_GetBufferSize(blob) <= 32)
        return 21;
    const unsigned char *bytes = ID3D10Blob_GetBufferPointer(blob);
    if (bytes[0] != 'D' || bytes[1] != 'X' || bytes[2] != 'B' || bytes[3] != 'C')
        return 22;
    ID3D12RootSignature *signature = NULL;
    if (FAILED(ID3D12Device_CreateRootSignature(device, 0, bytes, ID3D10Blob_GetBufferSize(blob),
                                               &IID_ID3D12RootSignature, (void **)&signature)) || !signature)
        return 23;
    ID3D12RootSignature_Release(signature);
    ID3D10Blob_Release(blob);
    return 0;
}

static HRESULT create_buffer(ID3D12Device *device, D3D12_HEAP_TYPE type,
                             D3D12_RESOURCE_STATES state, ID3D12Resource **buffer)
{
    const D3D12_HEAP_PROPERTIES properties = {.Type = type, .CreationNodeMask = 1, .VisibleNodeMask = 1};
    const D3D12_RESOURCE_DESC desc = {
        .Dimension = D3D12_RESOURCE_DIMENSION_BUFFER, .Width = 256, .Height = 1,
        .DepthOrArraySize = 1, .MipLevels = 1, .SampleDesc = {1, 0},
        .Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR,
    };
    return ID3D12Device_CreateCommittedResource(device, &properties, D3D12_HEAP_FLAG_NONE,
        &desc, state, NULL, &IID_ID3D12Resource, (void **)buffer);
}

struct sl_header { const void *next; GUID type; size_t version; };
struct sl_viewport { struct sl_header header; UINT index; };
struct sl_resource { struct sl_header header; UINT type; void *native, *memory, *view; UINT state; };
struct sl_tag { struct sl_header header; const struct sl_resource *resource; UINT type, lifecycle, extent[4]; };
struct sl_token;
struct sl_token_api { UINT (WINAPI *index)(const struct sl_token *); };
struct sl_token { const struct sl_token_api *vtable; struct sl_header header; };

__declspec(dllimport) int WINAPI slInit(const void *, UINT64);
__declspec(dllimport) int WINAPI slShutdown(void);
__declspec(dllimport) int WINAPI slSetD3DDevice(void *);
__declspec(dllimport) int WINAPI slGetNativeInterface(void *, void **);
__declspec(dllimport) int WINAPI slGetNewFrameToken(struct sl_token **, const UINT *);
__declspec(dllimport) int WINAPI slSetConstants(const void *, const void *, const void *);
__declspec(dllimport) int WINAPI slSetTagForFrame(const void *, const void *, const void *, UINT, void *);
__declspec(dllimport) int WINAPI slGetFeatureRequirements(UINT, void *);
__declspec(dllimport) int WINAPI slIsFeatureSupported(UINT, const void *);
__declspec(dllimport) int WINAPI slSetFeatureLoaded(UINT, unsigned char);
__declspec(dllimport) int WINAPI slGetFeatureFunction(UINT, const char *, void **);
__declspec(dllimport) int WINAPI slFreeResources(UINT, const void *);
__declspec(dllimport) int WINAPI slEvaluateFeature(UINT, const void *, const void *, UINT, void *);

static int streamline(ID3D12Device *device)
{
    const struct {
        struct sl_header header;
        UINT64 reserved[7], flags;
        UINT64 reserved2[5];
        UINT render_api;
    } preferences = {
        .header = {NULL,{0x1ca10965,0xbf8e,0x432b,{0x8d,0xa1,0x67,0x16,0xd8,0x79,0xfb,0x14}},1},
        .flags = 128, .render_api = 1,
    };
    const struct sl_viewport viewport = {
        {NULL,{0x171b6435,0x9b3c,0x4fc8,{0x99,0x94,0xfb,0xe5,0x25,0x69,0xaa,0xa4}},1}, 7,
    };
    const struct {
        struct sl_header header;
        unsigned char values[424];
    } constants = {
        .header = {NULL,{0xdcd35ad7,0x4e4a,0x4bad,{0xa9,0x0c,0xe0,0xc4,0x9e,0xb2,0x3a,0xfe}},2},
    };
    struct sl_header requirements = {
        NULL,{0x66714097,0xac6d,0x4bc6,{0x89,0x15,0x1e,0x0f,0x55,0xa6,0xb6,0x1f}},2,
    };
    ID3D12Device *native = NULL;
    struct sl_token *frame = NULL, *same = NULL;
    const UINT index = 42;
    void *function = device;
    if (slGetNewFrameToken(&frame, &index) != 23 ||
        slInit(&preferences, 0x0002000b0001fedcULL) || slSetD3DDevice(device) ||
        slGetNativeInterface(device, (void **)&native) || native != device)
        return 40;
    ID3D12Device_Release(native);
    if (slGetNewFrameToken(&frame, &index) || !frame || frame->vtable->index(frame) != index ||
        slGetNewFrameToken(&same, &index) || same != frame ||
        slSetConstants(&constants, frame, &viewport) || slSetConstants(&constants, frame, &viewport) != 27)
        return 41;
    ID3D12Resource *buffer = NULL;
    if (FAILED(create_buffer(device, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ, &buffer)))
        return 42;
    const struct sl_resource resource = {
        {NULL,{0x3a9d70cf,0x2418,0x4b72,{0x83,0x91,0x13,0xf8,0x72,0x1c,0x72,0x61}},1},
        1, buffer, NULL, NULL, D3D12_RESOURCE_STATE_GENERIC_READ,
    };
    struct sl_tag tag = {
        {NULL,{0x4c6a5aad,0xb445,0x496c,{0x87,0xff,0x1a,0xf3,0x84,0x5b,0xe6,0x53}},1},
        &resource, 3, 1, {0},
    };
    if (slSetTagForFrame(frame, &viewport, &tag, 1, NULL))
        return 43;
    ID3D12Resource_Release(buffer);
    tag.resource = NULL;
    if (slSetTagForFrame(frame, &viewport, &tag, 1, NULL) ||
        slGetFeatureRequirements(0, &requirements) != 31 ||
        slIsFeatureSupported(0, NULL) != 31 || slSetFeatureLoaded(0, 1) != 31 ||
        slGetFeatureFunction(0, "slDLSSSetOptions", &function) != 31 || function ||
        slFreeResources(0, &viewport) != 31 || slEvaluateFeature(0, frame, NULL, 0, NULL) != 25 ||
        slEvaluateFeature(0, frame, NULL, 0, device) != 31 ||
        slShutdown() || slGetNewFrameToken(&frame, &index) != 23)
        return 44;
    return 0;
}

static int copy_buffer(ID3D12Device *device)
{
    ID3D12Resource *upload = NULL, *readback = NULL;
    ID3D12CommandAllocator *allocator = NULL;
    ID3D12GraphicsCommandList *list = NULL;
    ID3D12CommandQueue *queue = NULL;
    ID3D12Fence *fence = NULL;
    void *data = NULL;
    if (FAILED(create_buffer(device, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ, &upload)) ||
        FAILED(create_buffer(device, D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COPY_DEST, &readback)) ||
        FAILED(ID3D12Resource_Map(upload, 0, NULL, &data)))
        return 30;
    *(uint32_t *)data = 0x12d3a55a;
    ID3D12Resource_Unmap(upload, 0, NULL);
    const D3D12_COMMAND_QUEUE_DESC queue_desc = {.Type = D3D12_COMMAND_LIST_TYPE_DIRECT};
    if (FAILED(ID3D12Device_CreateCommandQueue(device, &queue_desc, &IID_ID3D12CommandQueue, (void **)&queue)) ||
        FAILED(ID3D12Device_CreateCommandAllocator(device, D3D12_COMMAND_LIST_TYPE_DIRECT,
                                                  &IID_ID3D12CommandAllocator, (void **)&allocator)) ||
        FAILED(ID3D12Device_CreateCommandList(device, 0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator, NULL,
                                             &IID_ID3D12GraphicsCommandList, (void **)&list)) ||
        FAILED(ID3D12Device_CreateFence(device, 0, D3D12_FENCE_FLAG_NONE, &IID_ID3D12Fence, (void **)&fence)))
        return 31;
    ID3D12GraphicsCommandList_CopyBufferRegion(list, readback, 0, upload, 0, sizeof(uint32_t));
    if (FAILED(ID3D12GraphicsCommandList_Close(list)))
        return 32;
    HANDLE event = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (!event || FAILED(ID3D12Fence_SetEventOnCompletion(fence, 1, event)))
        return 33;
    ID3D12CommandList *lists[] = {(ID3D12CommandList *)list};
    ID3D12CommandQueue_ExecuteCommandLists(queue, 1, lists);
    if (FAILED(ID3D12CommandQueue_Signal(queue, fence, 1)) ||
        WaitForSingleObject(event, 5000) != WAIT_OBJECT_0 || ID3D12Fence_GetCompletedValue(fence) != 1)
        return 34;
    if (FAILED(ID3D12Resource_Map(readback, 0, NULL, &data)) || *(const uint32_t *)data != 0x12d3a55a)
        return 35;
    ID3D12Resource_Unmap(readback, 0, NULL);
    CloseHandle(event);
    ID3D12Fence_Release(fence);
    ID3D12GraphicsCommandList_Release(list);
    ID3D12CommandAllocator_Release(allocator);
    ID3D12CommandQueue_Release(queue);
    ID3D12Resource_Release(readback);
    ID3D12Resource_Release(upload);
    return 0;
}


static LRESULT CALLBACK graphics_window(HWND window,UINT msg,WPARAM wp,LPARAM lp)
{return DefWindowProcA(window,msg,wp,lp);}

static int draw_present(ID3D12Device *device,ID3D12CommandQueue *queue,
                        IDXGISwapChain3 *chain,HWND window,const float color[4],COLORREF expected)
{
    UINT index=IDXGISwapChain3_GetCurrentBackBufferIndex(chain);
    ID3D12Resource *buffer=NULL;
    ID3D12DescriptorHeap *heap=NULL;
    ID3D12CommandAllocator *allocator=NULL;
    ID3D12GraphicsCommandList *list=NULL;
    const D3D12_DESCRIPTOR_HEAP_DESC desc={.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV,.NumDescriptors=1};
    if(FAILED(IDXGISwapChain3_GetBuffer(chain,index,&IID_ID3D12Resource,(void**)&buffer)) ||
       FAILED(ID3D12Device_CreateDescriptorHeap(device,&desc,&IID_ID3D12DescriptorHeap,(void**)&heap)) ||
       FAILED(ID3D12Device_CreateCommandAllocator(device,D3D12_COMMAND_LIST_TYPE_DIRECT,
                                                  &IID_ID3D12CommandAllocator,(void**)&allocator)) ||
       FAILED(ID3D12Device_CreateCommandList(device,0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator,NULL,
                                            &IID_ID3D12GraphicsCommandList,(void**)&list)))
        return 70;
    D3D12_CPU_DESCRIPTOR_HANDLE rtv=ID3D12DescriptorHeap_GetCPUDescriptorHandleForHeapStart(heap);
    ID3D12Device_CreateRenderTargetView(device,buffer,NULL,rtv);
    D3D12_RESOURCE_BARRIER barrier={.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION,
        .Transition={.pResource=buffer,.Subresource=D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
            .StateBefore=D3D12_RESOURCE_STATE_PRESENT,.StateAfter=D3D12_RESOURCE_STATE_RENDER_TARGET}};
    ID3D12GraphicsCommandList_ResourceBarrier(list,1,&barrier);
    ID3D12GraphicsCommandList_ClearRenderTargetView(list,rtv,color,0,NULL);
    barrier.Transition.StateBefore=D3D12_RESOURCE_STATE_RENDER_TARGET;
    barrier.Transition.StateAfter=D3D12_RESOURCE_STATE_PRESENT;
    ID3D12GraphicsCommandList_ResourceBarrier(list,1,&barrier);
    if(FAILED(ID3D12GraphicsCommandList_Close(list))) return 71;
    ID3D12CommandList *lists[]={(ID3D12CommandList*)list};
    ID3D12CommandQueue_ExecuteCommandLists(queue,1,lists);
    if(IDXGISwapChain3_Present(chain,0,0)!=S_OK ||
       IDXGISwapChain3_GetCurrentBackBufferIndex(chain)==index) return 72;
#if defined(NT_EXPECT_DIRECT_WSI) || defined(NT_GRAPHICS_BENCHMARK)
    /* GDI is deliberately not the displayed framebuffer. Actual WSI
     * submission is checked by Present and host telemetry. */
    (void)window;(void)expected;
#else
    HDC dc=GetDC(window);
    if(!dc || GetPixel(dc,0,0)!=expected || !ReleaseDC(window,dc)) return 73;
#endif
    ID3D12GraphicsCommandList_Release(list);
    ID3D12CommandAllocator_Release(allocator);
    ID3D12DescriptorHeap_Release(heap);
    ID3D12Resource_Release(buffer);
    return 0;
}

#ifdef NT_GRAPHICS_BENCHMARK
#define FIXTURE_WINDOW_W 1280
#define FIXTURE_WINDOW_H 720
#define FIXTURE_FIRST_W 1280
#define FIXTURE_FIRST_H 720
#define FIXTURE_NEXT_W 1280
#define FIXTURE_NEXT_H 720
#define FIXTURE_REPEAT 120
#else
#define FIXTURE_WINDOW_W 96
#define FIXTURE_WINDOW_H 64
#define FIXTURE_FIRST_W 48
#define FIXTURE_FIRST_H 32
#define FIXTURE_NEXT_W 64
#define FIXTURE_NEXT_H 48
#define FIXTURE_REPEAT 24
#endif
static int presentation(ID3D12Device *device)
{
    const WNDCLASSA wc={.lpfnWndProc=graphics_window,.hInstance=GetModuleHandleA(NULL),
                        .lpszClassName="NTDXGIPresentation"};
    if(!RegisterClassA(&wc)) return 60;
    HWND window=CreateWindowExA(0,wc.lpszClassName,"DXGI real frame",WS_OVERLAPPEDWINDOW|WS_VISIBLE,
                               0,0,FIXTURE_WINDOW_W,FIXTURE_WINDOW_H,NULL,NULL,wc.hInstance,NULL);
    if(!window) return 61;
    ID3D12CommandQueue *queue=NULL;
    IDXGIFactory6 *factory=NULL;
    IDXGISwapChain1 *one=NULL;
    IDXGISwapChain3 *chain=NULL;
    const D3D12_COMMAND_QUEUE_DESC q={.Type=D3D12_COMMAND_LIST_TYPE_DIRECT};
    const DXGI_SWAP_CHAIN_DESC1 d={.Width=FIXTURE_FIRST_W,.Height=FIXTURE_FIRST_H,.Format=DXGI_FORMAT_R8G8B8A8_UNORM,
        .SampleDesc={1,0},.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT,.BufferCount=2,
        .Scaling=DXGI_SCALING_STRETCH,.SwapEffect=DXGI_SWAP_EFFECT_FLIP_DISCARD,
        .AlphaMode=DXGI_ALPHA_MODE_IGNORE};
    if(FAILED(ID3D12Device_CreateCommandQueue(device,&q,&IID_ID3D12CommandQueue,(void**)&queue))) return 76;
    if(FAILED(CreateDXGIFactory2(0,&IID_IDXGIFactory6,(void**)&factory))) return 77;
    HRESULT created=IDXGIFactory6_CreateSwapChainForHwnd(factory,(IUnknown*)queue,window,&d,NULL,NULL,&one);
#ifdef NT_EXPECT_DIRECT_REFUSAL
    if(created!=DXGI_ERROR_UNSUPPORTED || one) return 68;
    IDXGIFactory6_Release(factory);
    ID3D12CommandQueue_Release(queue);
    return DestroyWindow(window)?0:69;
#endif
    if(FAILED(created) || !one) return 62;
    if(FAILED(IDXGISwapChain1_QueryInterface(one,&IID_IDXGISwapChain3,(void**)&chain))) return 74;
    IDXGISwapChain1 *duplicate=NULL;
    if(IDXGIFactory6_CreateSwapChainForHwnd(factory,(IUnknown*)queue,window,&d,NULL,NULL,&duplicate)!=DXGI_ERROR_INVALID_CALL ||
       duplicate) return 75;
    IDXGISwapChain1_Release(one);
    DXGI_SWAP_CHAIN_DESC1 actual={0};
    HWND hwnd=NULL;
    if(IDXGISwapChain3_GetDesc1(chain,&actual)!=S_OK || actual.Width!=FIXTURE_FIRST_W || actual.BufferCount!=2 ||
       IDXGISwapChain3_GetHwnd(chain,&hwnd)!=S_OK || hwnd!=window ||
       IDXGISwapChain3_GetCurrentBackBufferIndex(chain)!=0 ||
       IDXGISwapChain3_Present(chain,0,DXGI_PRESENT_TEST)!=S_OK ||
       IDXGISwapChain3_GetCurrentBackBufferIndex(chain)!=0) return 63;
    const float red[]={1,0,0,1},green[]={0,1,0,1};
    int status=draw_present(device,queue,chain,window,red,RGB(255,0,0));
    if(status) return status;
#ifdef NT_EXPECT_DIRECT_WSI
    Sleep(200);
    DXGI_MODE_DESC target={.Width=112,.Height=80,.Format=DXGI_FORMAT_UNKNOWN};
    ID3D12Resource *identity=NULL,*after=NULL;
    if(IDXGISwapChain3_GetBuffer(chain,0,&IID_ID3D12Resource,(void**)&identity)!=S_OK ||
       IDXGISwapChain3_ResizeTarget(chain,&target)!=S_OK) return 78;
    Sleep(100);
    if(IDXGISwapChain3_GetBuffer(chain,0,&IID_ID3D12Resource,(void**)&after)!=S_OK || after!=identity)
        return 79;
    ID3D12Resource_Release(after);ID3D12Resource_Release(identity);
    UINT sw=0,sh=0;
    if(IDXGISwapChain3_SetSourceSize(chain,24,16)!=S_OK ||
       IDXGISwapChain3_GetSourceSize(chain,&sw,&sh)!=S_OK || sw!=24 || sh!=16 ||
       IDXGISwapChain3_SetSourceSize(chain,49,32)!=DXGI_ERROR_INVALID_CALL) return 80;
    status=draw_present(device,queue,chain,window,red,RGB(255,0,0));
    if(status) return status;
#endif
    ID3D12Resource *held=NULL;
    if(IDXGISwapChain3_GetBuffer(chain,0,&IID_ID3D12Resource,(void**)&held)!=S_OK ||
       IDXGISwapChain3_ResizeBuffers(chain,2,FIXTURE_NEXT_W,FIXTURE_NEXT_H,DXGI_FORMAT_UNKNOWN,0)!=DXGI_ERROR_INVALID_CALL)
        return 64;
    ID3D12Resource_Release(held);
    if(IDXGISwapChain3_ResizeBuffers(chain,2,FIXTURE_NEXT_W,FIXTURE_NEXT_H,DXGI_FORMAT_UNKNOWN,0)!=S_OK ||
       IDXGISwapChain3_GetDesc1(chain,&actual)!=S_OK || actual.Width!=FIXTURE_NEXT_W || actual.Height!=FIXTURE_NEXT_H ||
       IDXGISwapChain3_GetCurrentBackBufferIndex(chain)!=0) return 65;
#ifdef NT_EXPECT_DIRECT_WSI
    if(IDXGISwapChain3_GetSourceSize(chain,&sw,&sh)!=S_OK || sw!=FIXTURE_NEXT_W || sh!=FIXTURE_NEXT_H) return 81;
#endif
    status=draw_present(device,queue,chain,window,green,RGB(0,255,0));
    if(status) return status;
#if defined(NT_EXPECT_DIRECT_WSI) || defined(NT_GRAPHICS_BENCHMARK)
    /* Multiple wraps of the logical index exercise semaphore reuse. */
    for(unsigned i=0;i<FIXTURE_REPEAT;i++) {
        status=draw_present(device,queue,chain,window,green,RGB(0,255,0));
        if(status) return status;
    }
#endif
    UINT presents=0;
    if(IDXGISwapChain3_GetLastPresentCount(chain,&presents)!=S_OK ||
#ifdef NT_EXPECT_DIRECT_WSI
       presents!=27
#elif defined(NT_GRAPHICS_BENCHMARK)
       presents!=FIXTURE_REPEAT+2
#else
       presents!=2
#endif
       ) return 66;
    IDXGISwapChain3_Release(chain);IDXGIFactory6_Release(factory);
    ID3D12CommandQueue_Release(queue);
    if(!DestroyWindow(window)) return 67;
    return 0;
}

int import_fixture_entry(void)
{
    IDXGIFactory6 *factory = NULL, *parent = NULL;
    IDXGIFactory1 *factory1 = NULL;
    IDXGIAdapter1 *adapter = NULL, *same_adapter = NULL;
    ID3D12Device *device = NULL;
    DXGI_ADAPTER_DESC1 desc = {0}, same_desc = {0};
    if (CreateDXGIFactory1(&IID_IDXGIFactory1, (void **)&factory1) != S_OK || !factory1)
        return 10;
    IDXGIFactory1_Release(factory1);
    if (CreateDXGIFactory2(0, &IID_IDXGIFactory6, (void **)&factory) != S_OK || !factory ||
        !IDXGIFactory6_IsCurrent(factory))
        return 11;
    if (IDXGIFactory6_EnumAdapterByGpuPreference(factory, 0, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,
            &IID_IDXGIAdapter1, (void **)&adapter) != S_OK || !adapter ||
        IDXGIAdapter1_GetDesc1(adapter, &desc) != S_OK || !desc.Description[0])
        return 12;
    if (IDXGIAdapter1_GetParent(adapter, &IID_IDXGIFactory6, (void **)&parent) != S_OK || parent != factory ||
        IDXGIFactory6_EnumAdapterByLuid(parent, desc.AdapterLuid, &IID_IDXGIAdapter1,
                                       (void **)&same_adapter) != S_OK || !same_adapter ||
        IDXGIAdapter1_GetDesc1(same_adapter, &same_desc) != S_OK ||
        same_desc.AdapterLuid.LowPart != desc.AdapterLuid.LowPart || same_desc.VendorId != desc.VendorId)
        return 13;
    IDXGIAdapter1_Release(same_adapter);
    IDXGIFactory6 *independent = NULL;
    if (CreateDXGIFactory2(0, &IID_IDXGIFactory6, (void **)&independent) != S_OK || !independent ||
        IDXGIFactory6_EnumAdapterByLuid(independent, desc.AdapterLuid, &IID_IDXGIAdapter1, (void **)&same_adapter) != S_OK ||
        IDXGIAdapter1_GetDesc1(same_adapter, &same_desc) != S_OK ||
        same_desc.AdapterLuid.HighPart != desc.AdapterLuid.HighPart || same_desc.AdapterLuid.LowPart != desc.AdapterLuid.LowPart)
        return 17;
    IDXGIAdapter1_Release(same_adapter);
    IDXGIFactory6_Release(independent);
    const GUID private_id={0xa24c7211,0x1ac4,0x41b0,{1,2,3,4,5,6,7,8}};
    const UINT marker=0x5a12ff01;
    UINT bytes=0,actual=0;
    if(IDXGIFactory6_SetPrivateData(factory,&private_id,sizeof(marker),&marker)!=S_OK ||
       IDXGIFactory6_GetPrivateData(factory,&private_id,&bytes,NULL)!=S_OK || bytes!=sizeof(marker))
        return 18;
    bytes=1;
    if(IDXGIFactory6_GetPrivateData(factory,&private_id,&bytes,&actual)!=DXGI_ERROR_MORE_DATA ||
       bytes!=sizeof(marker) || actual) return 19;
    if(IDXGIFactory6_GetPrivateData(factory,&private_id,&bytes,&actual)!=S_OK ||
       actual!=marker || IDXGIFactory6_SetPrivateData(factory,&private_id,0,NULL)!=S_OK ||
       IDXGIFactory6_GetPrivateData(factory,&private_id,&bytes,&actual)!=DXGI_ERROR_NOT_FOUND)
        return 20;
    IDXGIFactory6_Release(parent);
    IDXGIFactory6_Release(factory);
    if (D3D12CreateDevice((IUnknown *)adapter, D3D_FEATURE_LEVEL_11_0, &IID_ID3D12Device, NULL) != S_FALSE ||
        D3D12CreateDevice((IUnknown *)adapter, D3D_FEATURE_LEVEL_11_0, &IID_ID3D12Device,
                          (void **)&device) != S_OK || !device)
        return 14;
    IDXGIAdapter1_Release(adapter);
    const LUID luid = ID3D12Device_GetAdapterLuid(device);
    if (ID3D12Device_GetNodeCount(device) != 1 || luid.LowPart != desc.AdapterLuid.LowPart ||
        luid.HighPart != desc.AdapterLuid.HighPart)
        return 15;
    ID3D12Device *same_device = NULL;
    if (ID3D12Device_QueryInterface(device, &IID_IUnknown, (void **)&same_device) != S_OK ||
        same_device != device)
        return 16;
    ID3D12Device_Release(same_device);
    int status = root_signatures(device);
    if (!status)
        status = copy_buffer(device);
    if (!status)
        status = streamline(device);
    if (!status)
        status = presentation(device);
    ID3D12Device_Release(device);
    return status;
}
