/* SPDX-License-Identifier: MIT */
/* Included by dxgi_linux.c. Original limited, synchronous HWND swapchain.
 * GPU D3D12 resources are supplied by libvkd3d. Presentation uses fenced
 * readback into the existing SDL/GDI window; this is NOT Vulkan WSI. */
#include "sync.h"
#include "winfile.h"

enum { CHAIN_MAX_BUFFERS=4,CHAIN_MAX_SIDE=4096,CHAIN_MAX_BYTES=128*1024*1024 };
#define CHAIN_OCCLUDED ((HRESULT)0x087a0001)
#define CHAIN_REMOVED ((HRESULT)0x887a0005)

struct chain_desc1 {
    UINT width,height,format;
    BOOL stereo;
    UINT sample_count,sample_quality,usage,count,scaling,effect,alpha,flags;
};
struct chain_mode { UINT width,height,refresh_num,refresh_den,format,scanline,scaling; };
struct chain_desc {
    struct chain_mode mode;
    UINT sample_count,sample_quality,usage,count;
    uintptr_t window;
    BOOL windowed;
    UINT effect,flags;
};
struct chain_fullscreen { UINT refresh_num,refresh_den,scanline,scaling; BOOL windowed; };
struct chain_present_params { UINT count; const void *dirty,*scroll_rect,*scroll_offset; };
_Static_assert(sizeof(struct chain_desc1)==48,"DXGI_SWAP_CHAIN_DESC1 ABI");
_Static_assert(sizeof(struct chain_desc)==72 && offsetof(struct chain_desc,window)==48,"DXGI_SWAP_CHAIN_DESC ABI");
_Static_assert(sizeof(struct chain_fullscreen)==20,"DXGI_SWAP_CHAIN_FULLSCREEN_DESC ABI");
_Static_assert(sizeof(struct chain_present_params)==32,"DXGI_PRESENT_PARAMETERS ABI");

static const GUID chain_iids[]={
    {0x3d3e2aa0,0x013f,0x4b2f,{0x8c,0x20,0x5e,0x9f,0x5f,0x3f,0x70,0x7e}},
    {0x310d36a0,0xd2e7,0x4c0a,{0xaa,0x04,0x6a,0x9d,0x23,0xb8,0x88,0x6a}},
    {0x790a45f7,0x0d42,0x4876,{0x98,0x3a,0x0a,0x55,0xcf,0xe6,0xf4,0xaa}},
    {0xa8be2ac4,0x199f,0x4946,{0xb3,0x31,0x79,0x59,0x9f,0xb9,0x8d,0xe7}},
    {0x94d99bdb,0xf1f8,0x4ab0,{0xb2,0x36,0x7d,0xa0,0x17,0x0e,0xda,0xb1}},
};
static const GUID chain_queue_iid={0x0ec870a6,0x5d7e,0x4c22,{0x8c,0xfc,0x5b,0xaa,0xe0,0x76,0x16,0xed}};
static const GUID chain_device_iid={0x189819f1,0x1db6,0x4b57,{0xbe,0x54,0x18,0x21,0x33,0x9b,0x85,0xf7}};
static const GUID chain_resource_iid={0x696442be,0xa72e,0x4059,{0xbc,0x79,0x5b,0x5c,0x98,0x04,0x0f,0xad}};
static const GUID chain_allocator_iid={0x6102dee4,0xaf59,0x4b09,{0xb9,0x99,0xb4,0x4d,0x73,0xf0,0x9b,0x24}};
static const GUID chain_list_iid={0x5b160d0f,0xac1b,0x4185,{0x8b,0xa8,0xb3,0xae,0x42,0xa5,0xa4,0x55}};
static const GUID chain_fence_iid={0x0a753dcf,0xc4d8,0x4b91,{0xad,0xf6,0xbe,0x5a,0x60,0xd9,0x5a,0x76}};

struct chain_buffers {
    ID3D12Resource *images[CHAIN_MAX_BUFFERS],*readback;
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT layout;
    UINT64 bytes;
};
struct nt_wsi;
struct readback_chain {
    const nt_guest_proc *vtable;
    atomic_uint refs;
    struct dxgi_factory *factory;
    ID3D12CommandQueue *queue;
    ID3D12Device *device;
    uintptr_t window;
    struct chain_desc1 desc;
    struct chain_buffers buffers;
    struct nt_wsi *wsi;
    bool direct,measure;
    unsigned sample_count;
    ID3D12CommandAllocator *allocator;
    ID3D12GraphicsCommandList *list;
    ID3D12Fence *fence;
    uintptr_t event;
    UINT64 sequence;
    UINT current,presents,source_width,source_height;
    bool broken;
    struct private_store private;
    bool admitted;
};
static HRESULT chain_wait(struct readback_chain *c);
static HRESULT chain_begin_wait(struct readback_chain *c);
static HRESULT chain_finish_wait(struct readback_chain *c);
#include "dxgi_wsi.inc"

static const nt_guest_proc readback_vtable[40];
static pthread_mutex_t chain_admission_lock=PTHREAD_MUTEX_INITIALIZER;
static struct readback_chain *active_chains[4];
static bool chain_admit(struct readback_chain *c)
{
    pthread_mutex_lock(&chain_admission_lock);
    struct readback_chain **slot=NULL;
    for(size_t i=0;i<ARRAY_COUNT(active_chains);++i) {
        if(active_chains[i] && active_chains[i]->window==c->window) {
            slot=NULL;break;
        }
        if(!active_chains[i] && !slot) slot=&active_chains[i];
    }
    if(slot) {*slot=c;c->admitted=true;}
    pthread_mutex_unlock(&chain_admission_lock);
    return c->admitted;
}
static void chain_remove(struct readback_chain *c)
{
    if(!c->admitted) return;
    pthread_mutex_lock(&chain_admission_lock);
    for(size_t i=0;i<ARRAY_COUNT(active_chains);++i)
        if(active_chains[i]==c) active_chains[i]=NULL;
    pthread_mutex_unlock(&chain_admission_lock);
}
static bool chain_native_object(IUnknown *object)
{
    if(!object) return false;
    Dl_info actual={0},provider={0};
    /* No conversion between incompatible COM object implementations.
     * dladdr accepts an address in the read-only ELF vtable mapping. */
    /* dlsym avoids a PLT address in the executable on Fedora. */
    void *address=dlsym(RTLD_DEFAULT,"vkd3d_create_device");
    if(!address) return false;
    return dladdr(object->lpVtbl,&actual) && dladdr(address,&provider) &&
           actual.dli_fbase==provider.dli_fbase;
}


static struct private_store *swapchain_private(IUnknown *object)
{
    if(object && (const void*)object->lpVtbl==readback_vtable)
        return &((struct readback_chain*)object)->private;
    return NULL;
}
static bool chain_dimensions(uintptr_t hwnd,struct chain_desc1 *d)
{
    if(!nt_runtime_desktop_active() || !nt_runtime_window_valid(hwnd)) return false;
    struct nt_rect rect;
    if(!nt_GetClientRect(hwnd,&rect)) return false;
    if(!d->width && rect.right>rect.left) d->width=(UINT)(rect.right-rect.left);
    if(!d->height && rect.bottom>rect.top) d->height=(UINT)(rect.bottom-rect.top);
    return d->width && d->height && d->width<=CHAIN_MAX_SIDE && d->height<=CHAIN_MAX_SIDE &&
           d->count>=2 && d->count<=CHAIN_MAX_BUFFERS &&
           (uint64_t)d->width*d->height*4*(d->count+1)<=CHAIN_MAX_BYTES;
}
static bool chain_supported(const struct chain_desc1 *d)
{
    return (d->format==DXGI_FORMAT_R8G8B8A8_UNORM ||
            (present_policy==NT_PRESENT_DIRECT && d->format==DXGI_FORMAT_B8G8R8A8_UNORM)) && !d->stereo &&
           d->sample_count==1 && d->sample_quality==0 && d->usage==0x20 &&
           d->scaling==0 && (d->effect==3 || d->effect==4) &&
           (d->alpha==0 || d->alpha==3) && d->flags==0;
}
static void chain_buffers_free(struct chain_buffers *b)
{
    for(size_t i=0;i<CHAIN_MAX_BUFFERS;++i)
        if(b->images[i]) ID3D12Resource_Release(b->images[i]);
    if(b->readback) ID3D12Resource_Release(b->readback);
    *b=(struct chain_buffers){0};
}
static HRESULT chain_buffers_new(ID3D12Device *device,const struct chain_desc1 *d,struct chain_buffers *out)
{
    *out=(struct chain_buffers){0};
    D3D12_RESOURCE_DESC desc={
        .Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D,.Width=d->width,.Height=d->height,
        .DepthOrArraySize=1,.MipLevels=1,.Format=DXGI_FORMAT_R8G8B8A8_UNORM,
        .SampleDesc={1,0},.Layout=D3D12_TEXTURE_LAYOUT_UNKNOWN,
        .Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET
    };
    D3D12_HEAP_PROPERTIES heap={.Type=D3D12_HEAP_TYPE_DEFAULT,.CreationNodeMask=1,.VisibleNodeMask=1};
    HRESULT hr=S_OK;
    for(UINT i=0;i<d->count;++i) {
        hr=ID3D12Device_CreateCommittedResource(device,&heap,D3D12_HEAP_FLAG_NONE,&desc,
                   D3D12_RESOURCE_STATE_PRESENT,NULL,&chain_resource_iid,(void**)&out->images[i]);
        if(FAILED(hr)) goto fail;
    }
    UINT rows=0;UINT64 row_bytes=0;
    ID3D12Device_GetCopyableFootprints(device,&desc,0,1,0,&out->layout,&rows,&row_bytes,&out->bytes);
    if(rows!=d->height || row_bytes!=(UINT64)d->width*4 || !out->bytes ||
       out->bytes>CHAIN_MAX_BYTES || out->layout.Offset!=0 ||
       out->layout.Footprint.RowPitch<d->width*4 || out->layout.Footprint.RowPitch>65536 ||
       (UINT64)out->layout.Footprint.RowPitch*(d->height-1)+row_bytes>out->bytes) {
        hr=E_FAIL;goto fail;
    }
    heap.Type=D3D12_HEAP_TYPE_READBACK;
    desc=(D3D12_RESOURCE_DESC){.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER,.Width=out->bytes,
        .Height=1,.DepthOrArraySize=1,.MipLevels=1,.SampleDesc={1,0},
        .Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR};
    hr=ID3D12Device_CreateCommittedResource(device,&heap,D3D12_HEAP_FLAG_NONE,&desc,
                D3D12_RESOURCE_STATE_COPY_DEST,NULL,&chain_resource_iid,(void**)&out->readback);
    if(SUCCEEDED(hr)) return hr;
fail:
    chain_buffers_free(out);
    return hr;
}

static ULONG NT_MS_ABI chain_addref(IUnknown *object)
{
    struct readback_chain *c=(void*)object;
    return atomic_fetch_add(&c->refs,1)+1;
}
static ULONG NT_MS_ABI chain_release(IUnknown *object)
{
    struct readback_chain *c=(void*)object;
    ULONG refs=atomic_fetch_sub(&c->refs,1)-1;
    if(!refs) {
        /* Failed queue/fence completion cannot prove that GPU use stopped.
         * Quarantine this object's bounded resources until process exit.
         * Do not release potentially live command buffers on a timeout. */
        if(c->broken) return 0;
        if(c->wsi && !nt_runtime_desktop_active()) {c->broken=true;return 0;}
        if(c->fence && c->event && FAILED(chain_wait(c))) return 0;
        if(c->wsi && !wsi_destroy(c)) {c->broken=true;return 0;}
        chain_remove(c);
        private_clear(&c->private);
        if(c->event) nt_graphics_fence_close(c->event);
        if(c->fence) ID3D12Fence_Release(c->fence);
        if(c->list) ID3D12GraphicsCommandList_Release(c->list);
        if(c->allocator) ID3D12CommandAllocator_Release(c->allocator);
        chain_buffers_free(&c->buffers);
        if(c->device) ID3D12Device_Release(c->device);
        if(c->queue) ID3D12CommandQueue_Release(c->queue);
        if(c->factory) factory_release((void*)c->factory);
        free(c);
    }
    return refs;
}
static HRESULT NT_MS_ABI chain_query(IUnknown *object,REFIID iid,void **out)
{return query_object(object,iid,out,chain_iids,ARRAY_COUNT(chain_iids));}
static HRESULT NT_MS_ABI chain_parent(IUnknown *object,REFIID iid,void **out)
{
    struct readback_chain *c=(void*)object;
    return factory_query((void*)c->factory,iid,out);
}
static HRESULT NT_MS_ABI chain_device(IUnknown *object,REFIID iid,void **out)
{
    struct readback_chain *c=(void*)object;
    if(!out) return E_POINTER;
    *out=NULL;
    return iid?ID3D12Device_QueryInterface(c->device,iid,out):E_INVALIDARG;
}
static HRESULT chain_begin_wait(struct readback_chain *c)
{
    if(c->broken || c->sequence==UINT64_MAX-1) return CHAIN_REMOVED;
    HRESULT hr=ID3D12CommandQueue_Signal(c->queue,c->fence,++c->sequence);
    if(FAILED(hr)) c->broken=true;
    return hr;
}
static HRESULT chain_finish_wait(struct readback_chain *c)
{
    if(c->broken) return CHAIN_REMOVED;
    UINT64 value=c->sequence;
    UINT64 completed=ID3D12Fence_GetCompletedValue(c->fence);
    if(completed==value) return S_OK;
    if(completed==UINT64_MAX) {c->broken=true;return CHAIN_REMOVED;}
    HRESULT hr=ID3D12Fence_SetEventOnCompletion(c->fence,value,(HANDLE)c->event);
    if(SUCCEEDED(hr) && nt_graphics_fence_wait(c->event,10000) &&
       ID3D12Fence_GetCompletedValue(c->fence)==value) return S_OK;
    c->broken=true;
    return FAILED(hr)?hr:CHAIN_REMOVED;
}
static HRESULT chain_wait(struct readback_chain *c)
{
    HRESULT hr=chain_begin_wait(c);
    return FAILED(hr)?hr:chain_finish_wait(c);
}
static HRESULT chain_present_impl(IUnknown *object,UINT interval,UINT flags)
{
    struct readback_chain *c=(void*)object;
    if(!nt_runtime_desktop_active() || !nt_runtime_window_valid(c->window)) return NT_DXGI_ERROR_INVALID_CALL;
    if(interval>(c->direct?1u:0u) || (flags&~1u)) return NT_DXGI_ERROR_UNSUPPORTED;
    if(c->broken) return CHAIN_REMOVED;
    if(c->direct) {
        if(!c->wsi) return CHAIN_REMOVED;
        int visibility=nt_runtime_vulkan_window_status(c->window,c->wsi->native);
        if(!visibility) return NT_DXGI_ERROR_INVALID_CALL;
        if(visibility==2) return CHAIN_OCCLUDED;
        if(flags&1) return c->wsi->stale?NT_DXGI_ERROR_NOT_CURRENTLY_AVAILABLE:S_OK;
        return wsi_present(c);
    }
    if(flags&1) return S_OK; /* test only; no copy or index change */
    HRESULT hr=ID3D12CommandAllocator_Reset(c->allocator);
    if(SUCCEEDED(hr)) hr=ID3D12GraphicsCommandList_Reset(c->list,c->allocator,NULL);
    if(FAILED(hr)) return hr;
    ID3D12Resource *image=c->buffers.images[c->current];
    D3D12_RESOURCE_BARRIER barrier={.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION,
        .Transition={.pResource=image,.Subresource=D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
            .StateBefore=D3D12_RESOURCE_STATE_PRESENT,.StateAfter=D3D12_RESOURCE_STATE_COPY_SOURCE}};
    ID3D12GraphicsCommandList_ResourceBarrier(c->list,1,&barrier);
    D3D12_TEXTURE_COPY_LOCATION dest={.pResource=c->buffers.readback,
        .Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT,.PlacedFootprint=c->buffers.layout};
    D3D12_TEXTURE_COPY_LOCATION src={.pResource=image,
        .Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX,.SubresourceIndex=0};
    ID3D12GraphicsCommandList_CopyTextureRegion(c->list,&dest,0,0,0,&src,NULL);
    barrier.Transition.StateBefore=D3D12_RESOURCE_STATE_COPY_SOURCE;
    barrier.Transition.StateAfter=D3D12_RESOURCE_STATE_PRESENT;
    ID3D12GraphicsCommandList_ResourceBarrier(c->list,1,&barrier);
    hr=ID3D12GraphicsCommandList_Close(c->list);
    if(FAILED(hr)) return hr;
    ID3D12CommandList *lists[]={(ID3D12CommandList*)c->list};
    ID3D12CommandQueue_ExecuteCommandLists(c->queue,1,lists);
    if(FAILED(hr=chain_wait(c))) return hr;
    D3D12_RANGE read={0,(SIZE_T)c->buffers.bytes},written={0,0};
    void *pixels=NULL;
    hr=ID3D12Resource_Map(c->buffers.readback,0,&read,&pixels);
    if(FAILED(hr)) return hr;
    int result=nt_runtime_present_rgba(c->window,pixels,c->desc.width,c->desc.height,
                                      c->buffers.layout.Footprint.RowPitch);
    ID3D12Resource_Unmap(c->buffers.readback,0,&written);
    if(result==1) {
        c->current=(c->current+1)%c->desc.count;
        ++c->presents;
        return S_OK;
    }
    return result==2?CHAIN_OCCLUDED:NT_DXGI_ERROR_INVALID_CALL;
}
/* Opt-in bounded per-Present sampling, including D3D12 ordering wait.
 * CPU-call duration is not scanout latency. No logging in normal mode. */
static HRESULT NT_MS_ABI chain_present(IUnknown *object,UINT interval,UINT flags)
{
    struct readback_chain *c=(void*)object;
    bool measure=c->measure && !(flags&1u);
    uint64_t start=measure?wsi_now():0;
    HRESULT hr=chain_present_impl(object,interval,flags);
    if(measure && c->sample_count<256 && hr==S_OK) {
        c->sample_count++;
        fprintf(stderr,"NT-PRESENT-SAMPLE mode=%s width=%u height=%u frame=%u ns=%" PRIu64 "\n",
            c->direct?"direct":"diagnostic-readback",c->desc.width,c->desc.height,
            c->presents,wsi_now()-start);
    }
    return hr;
}
static HRESULT NT_MS_ABI chain_getbuffer(IUnknown *object,UINT index,REFIID iid,void **out)
{
    struct readback_chain *c=(void*)object;
    if(!out) return E_POINTER;
    *out=NULL;
    if(index>=c->desc.count || !iid) return NT_DXGI_ERROR_INVALID_CALL;
    return ID3D12Resource_QueryInterface(c->buffers.images[index],iid,out);
}
static HRESULT NT_MS_ABI chain_set_fullscreen(IUnknown *object,BOOL full,IUnknown *output)
{(void)object;return full || output?NT_DXGI_ERROR_UNSUPPORTED:S_OK;}
static HRESULT NT_MS_ABI chain_get_fullscreen(IUnknown *object,BOOL *full,void **output)
{
    (void)object;if(output) *output=NULL;
    if(!full) return E_INVALIDARG;
    *full=false;return S_OK;
}
static HRESULT NT_MS_ABI chain_getdesc(IUnknown *object,struct chain_desc *out)
{
    struct readback_chain *c=(void*)object;
    if(!out) return E_POINTER;
    *out=(struct chain_desc){.mode={.width=c->desc.width,.height=c->desc.height,.format=c->desc.format},
        .sample_count=1,.usage=c->desc.usage,.count=c->desc.count,.window=c->window,
        .windowed=true,.effect=c->desc.effect,.flags=c->desc.flags};
    return S_OK;
}
static HRESULT NT_MS_ABI chain_resize(IUnknown *object,UINT count,UINT width,UINT height,UINT format,UINT flags)
{
    struct readback_chain *c=(void*)object;
    if(c->broken) return CHAIN_REMOVED;
    if(!nt_runtime_desktop_active() || !nt_runtime_window_valid(c->window)) return NT_DXGI_ERROR_INVALID_CALL;
    struct chain_desc1 d=c->desc;
    d.count=count?count:d.count;d.width=width;d.height=height;
    if(format) d.format=format;
    d.flags=flags;
    if(!chain_supported(&d) || !chain_dimensions(c->window,&d)) return NT_DXGI_ERROR_INVALID_CALL;
    HRESULT hr=chain_wait(c);
    if(FAILED(hr)) return hr;
    for(UINT i=0;i<c->desc.count;++i) {
        ULONG refs=ID3D12Resource_AddRef(c->buffers.images[i]);
        ID3D12Resource_Release(c->buffers.images[i]);
        if(refs!=2) return NT_DXGI_ERROR_INVALID_CALL;
    }
    if(c->direct) {
        /* Old WSI must be retired before acquiring a new native lease.
         * Failure after retirement is explicit device removal, not a
         * fake success or fallback to readback. */
        if(!c->wsi || !wsi_resources_idle(c->wsi)) return NT_DXGI_ERROR_INVALID_CALL;
        if(!wsi_destroy(c)) {c->broken=true;return CHAIN_REMOVED;}
        c->desc=d;c->current=0;c->source_width=d.width;c->source_height=d.height;
        hr=wsi_create(c,&d);
        if(FAILED(hr)) {
            if(!c->broken) (void)wsi_destroy(c);
            c->broken=true;return hr;
        }
        return S_OK;
    }
    struct chain_buffers next;
    if(FAILED(hr=chain_buffers_new(c->device,&d,&next))) return hr;
    chain_buffers_free(&c->buffers);c->buffers=next;c->desc=d;c->current=0;
    c->source_width=d.width;c->source_height=d.height;
    return S_OK;
}
static HRESULT NT_MS_ABI chain_resize_target(IUnknown *object,const struct chain_mode *mode)
{
    struct readback_chain *c=(void*)object;
    if(!mode || !mode->width || !mode->height || mode->width>CHAIN_MAX_SIDE ||
       mode->height>CHAIN_MAX_SIDE || (mode->format && mode->format!=c->desc.format))
        return NT_DXGI_ERROR_INVALID_CALL;
    /* Windowed ResizeTarget changes only the client extent. No claim
     * of exclusive display-mode or refresh-rate switching. */
    if(!c->direct || mode->refresh_num || mode->refresh_den || mode->scanline || mode->scaling)
        return NT_DXGI_ERROR_UNSUPPORTED;
    if(c->broken) return CHAIN_REMOVED;
    if(!nt_runtime_desktop_active() || !c->wsi || !nt_runtime_window_valid(c->window))
        return NT_DXGI_ERROR_INVALID_CALL;
    if(!nt_SetWindowPos(c->window,0,0,0,(int32_t)mode->width,(int32_t)mode->height,2|4|16))
        return NT_DXGI_ERROR_INVALID_CALL;
    c->wsi->stale=true;
    return S_OK;
}
static HRESULT NT_MS_ABI chain_no_output(IUnknown *object,void **out)
{(void)object;return unavailable_output(out);}
static HRESULT NT_MS_ABI chain_statistics(IUnknown *object,void *out)
{(void)object;(void)out;return NT_DXGI_ERROR_UNSUPPORTED;}
static HRESULT NT_MS_ABI chain_count(IUnknown *object,UINT *out)
{
    if(!out) return E_POINTER;
    *out=((struct readback_chain*)object)->presents;return S_OK;
}
static HRESULT NT_MS_ABI chain_getdesc1(IUnknown *object,struct chain_desc1 *out)
{
    if(!out) return E_POINTER;
    *out=((struct readback_chain*)object)->desc;return S_OK;
}
static HRESULT NT_MS_ABI chain_fullscreen_desc(IUnknown *object,struct chain_fullscreen *out)
{
    (void)object;if(!out) return E_POINTER;
    *out=(struct chain_fullscreen){.windowed=true};return S_OK;
}
static HRESULT NT_MS_ABI chain_hwnd(IUnknown *object,uintptr_t *out)
{
    if(!out) return E_POINTER;
    *out=((struct readback_chain*)object)->window;return S_OK;
}
static HRESULT NT_MS_ABI chain_core(IUnknown *object,REFIID iid,void **out)
{(void)object;(void)iid;return unavailable_output(out);}
static HRESULT NT_MS_ABI chain_present1(IUnknown *object,UINT interval,UINT flags,const struct chain_present_params *params)
{
    if(!params || params->count || params->dirty || params->scroll_rect || params->scroll_offset)
        return NT_DXGI_ERROR_UNSUPPORTED;
    return chain_present(object,interval,flags);
}
static BOOL NT_MS_ABI chain_false(IUnknown *object){(void)object;return false;}
static HRESULT NT_MS_ABI chain_set_color(IUnknown *object,const void *color)
{(void)object;(void)color;return NT_DXGI_ERROR_UNSUPPORTED;}
static HRESULT NT_MS_ABI chain_get_color(IUnknown *object,void *color)
{(void)object;(void)color;return NT_DXGI_ERROR_UNSUPPORTED;}
static HRESULT NT_MS_ABI chain_set_rotation(IUnknown *object,UINT rotation)
{(void)object;return rotation==1?S_OK:NT_DXGI_ERROR_UNSUPPORTED;}
static HRESULT NT_MS_ABI chain_get_rotation(IUnknown *object,UINT *rotation)
{(void)object;if(!rotation)return E_POINTER;*rotation=1;return S_OK;}
static HRESULT NT_MS_ABI chain_set_source(IUnknown *object,UINT w,UINT h)
{
    struct readback_chain *c=(void*)object;
    if(!w || !h || w>c->desc.width || h>c->desc.height) return NT_DXGI_ERROR_INVALID_CALL;
    if(c->broken) return CHAIN_REMOVED;
    if(!c->direct) return w==c->desc.width && h==c->desc.height?S_OK:NT_DXGI_ERROR_UNSUPPORTED;
    if(!nt_runtime_desktop_active() || !c->wsi || !nt_runtime_window_valid(c->window)) return NT_DXGI_ERROR_INVALID_CALL;
    if(w==c->source_width && h==c->source_height) return S_OK;
    HRESULT hr=chain_wait(c);
    if(FAILED(hr)) return hr;
    if(wsi_queue_idle(c)!=VK_SUCCESS) {c->broken=true;return CHAIN_REMOVED;}
    wsi_invalidate_commands(c->wsi);
    c->source_width=w;c->source_height=h;
    return S_OK;
}
static HRESULT NT_MS_ABI chain_get_source(IUnknown *object,UINT *w,UINT *h)
{
    struct readback_chain *c=(void*)object;
    if(!w || !h) return E_POINTER;
    *w=c->source_width;*h=c->source_height;return S_OK;
}
static HRESULT NT_MS_ABI chain_set_latency(IUnknown *object,UINT latency)
{(void)object;(void)latency;return NT_DXGI_ERROR_UNSUPPORTED;}
static HRESULT NT_MS_ABI chain_get_latency(IUnknown *object,UINT *latency)
{(void)object;(void)latency;return NT_DXGI_ERROR_UNSUPPORTED;}
static HANDLE NT_MS_ABI chain_waitable(IUnknown *object)
{(void)object;return NULL;}
static UINT NT_MS_ABI chain_current(IUnknown *object)
{return ((struct readback_chain*)object)->current;}
static HRESULT NT_MS_ABI chain_color_support(IUnknown *object,UINT space,UINT *flags)
{(void)object;if(!flags)return E_POINTER;*flags=space==0?1u:0u;return S_OK;}
static HRESULT NT_MS_ABI chain_color_space(IUnknown *object,UINT space)
{(void)object;return space==0?S_OK:NT_DXGI_ERROR_UNSUPPORTED;}
static HRESULT NT_MS_ABI chain_resize1(IUnknown *object,UINT count,UINT w,UINT h,UINT format,
                                     UINT flags,const UINT *masks,IUnknown *const *queues)
{
    if(masks || queues) return NT_DXGI_ERROR_UNSUPPORTED;
    return chain_resize(object,count,w,h,format,flags);
}
#define CHAIN_METHOD(fn) ((nt_guest_proc)(fn))
static const nt_guest_proc readback_vtable[40]={
    CHAIN_METHOD(chain_query),CHAIN_METHOD(chain_addref),CHAIN_METHOD(chain_release),
    CHAIN_METHOD(set_data),CHAIN_METHOD(set_interface),CHAIN_METHOD(get_data),CHAIN_METHOD(chain_parent),
    CHAIN_METHOD(chain_device),CHAIN_METHOD(chain_present),CHAIN_METHOD(chain_getbuffer),
    CHAIN_METHOD(chain_set_fullscreen),CHAIN_METHOD(chain_get_fullscreen),CHAIN_METHOD(chain_getdesc),
    CHAIN_METHOD(chain_resize),CHAIN_METHOD(chain_resize_target),CHAIN_METHOD(chain_no_output),
    CHAIN_METHOD(chain_statistics),CHAIN_METHOD(chain_count),CHAIN_METHOD(chain_getdesc1),
    CHAIN_METHOD(chain_fullscreen_desc),CHAIN_METHOD(chain_hwnd),CHAIN_METHOD(chain_core),
    CHAIN_METHOD(chain_present1),CHAIN_METHOD(chain_false),CHAIN_METHOD(chain_no_output),
    CHAIN_METHOD(chain_set_color),CHAIN_METHOD(chain_get_color),CHAIN_METHOD(chain_set_rotation),
    CHAIN_METHOD(chain_get_rotation),CHAIN_METHOD(chain_set_source),CHAIN_METHOD(chain_get_source),
    CHAIN_METHOD(chain_set_latency),CHAIN_METHOD(chain_get_latency),CHAIN_METHOD(chain_waitable),
    CHAIN_METHOD(chain_set_color),CHAIN_METHOD(chain_get_color),CHAIN_METHOD(chain_current),
    CHAIN_METHOD(chain_color_support),CHAIN_METHOD(chain_color_space),CHAIN_METHOD(chain_resize1)
};
#undef CHAIN_METHOD

static HRESULT readback_create(IUnknown *factory,IUnknown *device,uintptr_t hwnd,
                               const struct chain_desc1 *desc,const struct chain_fullscreen *fullscreen,
                               IUnknown *output,void **out)
{
    if(!out) return E_POINTER;
    *out=NULL;
    if(present_policy==NT_PRESENT_INVALID) return E_INVALIDARG;
    if(!chain_native_object(device) || !desc || output || (fullscreen && !fullscreen->windowed))
        return NT_DXGI_ERROR_INVALID_CALL;
    struct chain_desc1 d=*desc;
    if(!chain_supported(&d) || !chain_dimensions(hwnd,&d))
        return NT_DXGI_ERROR_UNSUPPORTED;
    struct readback_chain *c=calloc(1,sizeof(*c));
    if(!c) return E_OUTOFMEMORY;
    c->vtable=readback_vtable;atomic_init(&c->refs,1);c->window=hwnd;c->desc=d;c->source_width=d.width;c->source_height=d.height;
    c->direct=present_policy==NT_PRESENT_DIRECT;
    const char *measure=getenv("NT_GRAPHICS_MEASURE");
    c->measure=measure && !strcmp(measure,"1");
    HRESULT hr=NT_DXGI_ERROR_INVALID_CALL;
    if(!chain_admit(c)) goto fail;
    hr=IUnknown_QueryInterface(device,&chain_queue_iid,(void**)&c->queue);
    if(FAILED(hr)) goto fail;
    if(!chain_native_object((IUnknown*)c->queue)) {hr=NT_DXGI_ERROR_UNSUPPORTED;goto fail;}
    /* libvkd3d's public MS-x64 aggregate-return ABI uses an explicit
     * output pointer after This (also on older generated C headers). */
    typedef D3D12_COMMAND_QUEUE_DESC *(NT_MS_ABI *queue_desc_fn)(ID3D12CommandQueue*,D3D12_COMMAND_QUEUE_DESC*);
    queue_desc_fn get_desc=NULL;
    _Static_assert(sizeof(get_desc)==sizeof(c->queue->lpVtbl->GetDesc),"queue descriptor ABI");
    memcpy(&get_desc,&c->queue->lpVtbl->GetDesc,sizeof(get_desc));
    D3D12_COMMAND_QUEUE_DESC queue_desc={0};
    get_desc(c->queue,&queue_desc);
    if(queue_desc.Type!=D3D12_COMMAND_LIST_TYPE_DIRECT || queue_desc.NodeMask>1) {
        hr=NT_DXGI_ERROR_UNSUPPORTED;goto fail;
    }
    hr=ID3D12CommandQueue_GetDevice(c->queue,&chain_device_iid,(void**)&c->device);
    if(FAILED(hr)) goto fail;
    if(!chain_native_object((IUnknown*)c->device)) {hr=NT_DXGI_ERROR_UNSUPPORTED;goto fail;}
    if(c->direct) {
        hr=ID3D12Device_CreateFence(c->device,0,D3D12_FENCE_FLAG_NONE,&chain_fence_iid,(void**)&c->fence);
        if(FAILED(hr)) goto fail;
        c->event=nt_graphics_fence_create();
        if(!c->event) {hr=E_OUTOFMEMORY;goto fail;}
        hr=wsi_create(c,&d);
        if(FAILED(hr)) goto fail;
        c->factory=(void*)factory;factory_ref(factory);
        *out=c;return S_OK;
    }
    hr=chain_buffers_new(c->device,&d,&c->buffers);
    if(FAILED(hr)) goto fail;
    hr=ID3D12Device_CreateCommandAllocator(c->device,D3D12_COMMAND_LIST_TYPE_DIRECT,
                                           &chain_allocator_iid,(void**)&c->allocator);
    if(FAILED(hr)) goto fail;
    hr=ID3D12Device_CreateCommandList(c->device,0,D3D12_COMMAND_LIST_TYPE_DIRECT,c->allocator,NULL,
                                      &chain_list_iid,(void**)&c->list);
    if(FAILED(hr)) goto fail;
    hr=ID3D12GraphicsCommandList_Close(c->list);
    if(FAILED(hr)) goto fail;
    hr=ID3D12Device_CreateFence(c->device,0,D3D12_FENCE_FLAG_NONE,&chain_fence_iid,(void**)&c->fence);
    if(FAILED(hr)) goto fail;
    c->event=nt_graphics_fence_create();
    if(!c->event) {hr=E_OUTOFMEMORY;goto fail;}
    c->factory=(void*)factory;factory_ref(factory);
    *out=c;return S_OK;
fail:
    fprintf(stderr,"NT-DXGI swapchain creation failed: 0x%08x\n",(unsigned)hr);
    chain_release((void*)c);
    return hr;
}
