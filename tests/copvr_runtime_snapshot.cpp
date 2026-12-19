#define XR_NO_PROTOTYPES
#include "../src/copvr/xr_runtime_metrics.hpp"
#include <cassert>
#include <limits>
#include <cstdio>

namespace {
int queries=0;
bool state=false, fail=false;
const char* names[]={
    "/perfmetrics_meta/app/cpu_frametime",
    "/perfmetrics_meta/app/gpu_frametime",
    "/perfmetrics_meta/device/gpu_utilization",
    "/perfmetrics_meta/compositor/dropped_frame_count",
    "/perfmetrics_meta/compositor/spacewarp_mode",
    "/perfmetrics_meta/app/unrelated"
};
XrResult XRAPI_PTR enumerate(XrInstance,uint32_t cap,uint32_t* n,XrPath* paths){
    *n=6;
    if(cap)for(unsigned i=0;i<*n;++i)paths[i]=i+1;
    return XR_SUCCESS;
}
XrResult XRAPI_PTR pathName(XrInstance,XrPath path,uint32_t capacity,uint32_t* length,char* text){
    *length=uint32_t(std::strlen(names[path-1]))+1;
    assert(capacity>=*length);
    std::memcpy(text,names[path-1],*length);
    return XR_SUCCESS;
}
XrResult XRAPI_PTR enable(XrSession,const XrPerformanceMetricsStateMETA* info){
    state=info->enabled==XR_TRUE;
    return XR_SUCCESS;
}
XrResult XRAPI_PTR enabled(XrSession,XrPerformanceMetricsStateMETA* info){
    info->enabled=state;
    return XR_SUCCESS;
}
XrResult XRAPI_PTR query(XrSession,XrPath path,XrPerformanceMetricsCounterMETA* dst){
    ++queries;
    if(fail && path==1)return XR_ERROR_RUNTIME_FAILURE;
    dst->counterFlags=XR_PERFORMANCE_METRICS_COUNTER_ANY_VALUE_VALID_BIT_META;
    if(path<4){
        dst->counterUnit=path<=2?XR_PERFORMANCE_METRICS_COUNTER_UNIT_MILLISECONDS_META:XR_PERFORMANCE_METRICS_COUNTER_UNIT_PERCENTAGE_META;
        dst->floatValue=path==1?13.5f:path==2?17.25f:92.f;
        dst->counterFlags|=XR_PERFORMANCE_METRICS_COUNTER_FLOAT_VALUE_VALID_BIT_META;
        if(fail && path==2)dst->floatValue=std::numeric_limits<float>::quiet_NaN();
        if(fail && path==3)dst->counterUnit=XR_PERFORMANCE_METRICS_COUNTER_UNIT_GENERIC_META;
    }else{
        dst->counterUnit=XR_PERFORMANCE_METRICS_COUNTER_UNIT_GENERIC_META;
        dst->uintValue=path==4?100000123:0;
        if(!fail)dst->counterFlags|=XR_PERFORMANCE_METRICS_COUNTER_UINT_VALUE_VALID_BIT_META;
    }
    return XR_SUCCESS;
}
XrResult XRAPI_PTR resolve(XrInstance,const char* name,PFN_xrVoidFunction* p){
    if(!std::strcmp(name,"xrEnumeratePerformanceMetricsCounterPathsMETA"))*p=reinterpret_cast<PFN_xrVoidFunction>(enumerate);
    else if(!std::strcmp(name,"xrPathToString"))*p=reinterpret_cast<PFN_xrVoidFunction>(pathName);
    else if(!std::strcmp(name,"xrGetPerformanceMetricsStateMETA"))*p=reinterpret_cast<PFN_xrVoidFunction>(enabled);
    else if(!std::strcmp(name,"xrSetPerformanceMetricsStateMETA"))*p=reinterpret_cast<PFN_xrVoidFunction>(enable);
    else if(!std::strcmp(name,"xrQueryPerformanceMetricsCounterMETA"))*p=reinterpret_cast<PFN_xrVoidFunction>(query);
    else return XR_ERROR_FUNCTION_UNSUPPORTED;
    return XR_SUCCESS;
}
}
int main(){
    XrInstance i=(XrInstance)(uintptr_t)1;
    XrSession s=(XrSession)(uintptr_t)2;
    copvr::RuntimeMetrics metrics;
    metrics.log=[](const std::string&){};
    metrics.requested=metrics.paceOnly=true;
    metrics.initialize(resolve,i);metrics.begin(s);
    assert(!metrics.active && metrics.snapshot(s).dropped==-1);
    metrics.supported=true;metrics.initialize(resolve,i);metrics.begin(s);
    assert(metrics.active && metrics.changedState && state && metrics.counters.size()==5);
    for(int n=0;n<180;++n)metrics.sample(s,true,true);
    assert(!queries);
    auto a=metrics.snapshot(s);
    assert(queries==5 && a.cpuMs==13.5 && a.gpuMs==17.25 && a.gpuLoad==92);
    assert(a.dropped==100000123 && a.warpMode==0);
    fail=true;
    a=metrics.snapshot(s);
    assert(a.cpuMs<0 && a.gpuMs<0 && a.gpuLoad<0 && a.dropped<0 && a.warpMode<0);
    metrics.end(s);
    assert(!state && !metrics.active && !metrics.changedState && metrics.snapshot(s).cpuMs<0);
    state=true;
    metrics.begin(s);metrics.end(s);
    assert(state && queries==10);
    puts("PASS runtime metric selection, missing or invalid values, session state restoration");
}
