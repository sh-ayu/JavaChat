#pragma once
#include <android/looper.h>
#include <android/keycodes.h>
#include <jni.h>
#include <sys/timerfd.h>
#include <unistd.h>
#include <atomic>
#include <chrono>

namespace javachat::android {
// UI looper only. Never read the actual text or slice UTF-16; the focused
// Android editor handles composition, selections and grapheme boundaries.
class DeleteRepeat {
    std::atomic<long long> validUntil{};
    std::atomic<JavaVM*> vm{};
    static long long now() {
        using namespace std::chrono;
        return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
    }
    struct State { int fd = -1; bool held = false; long long start = 0; };
    static State& state() { static thread_local State s; return s; }
    bool erase() {
        JNIEnv* e{};
        auto* machine = vm.load();
        if (!machine || machine->GetEnv(reinterpret_cast<void**>(&e),JNI_VERSION_1_6)!=JNI_OK ||
            e->ExceptionCheck()) return false;
        if (e->PushLocalFrame(12)<0) { e->ExceptionClear(); return false; }
        auto dispatch = [&]() -> bool {
            auto cls = e->FindClass("com/mojang/minecraftpe/MainActivity");
            if (!cls) return false;
            auto instance = e->GetStaticFieldID(cls,"mInstance","Lcom/mojang/minecraftpe/MainActivity;");
            if (!instance) return false;
            auto activity = e->GetStaticObjectField(cls,instance);
            if (!activity) return false;
            auto field = e->GetFieldID(cls,"textInputWidget","Lcom/mojang/minecraftpe/TextInputProxyEditTextbox;");
            if (!field) return false;
            auto widget = e->GetObjectField(activity,field);
            if (!widget) return false;
            auto view = e->GetObjectClass(widget);
            if (!view) return false;
            for (auto check : {"hasFocus","hasWindowFocus","isShown"}) {
                auto id = e->GetMethodID(view,check,"()Z");
                if (!id || !e->CallBooleanMethod(widget,id) || e->ExceptionCheck()) return false;
            }
            auto key = e->FindClass("android/view/KeyEvent");
            if (!key) return false;
            auto ctor = e->GetMethodID(key,"<init>","(II)V");
            if (!ctor) return false;
            auto send = e->GetMethodID(view,"dispatchKeyEvent","(Landroid/view/KeyEvent;)Z");
            if (!send) return false;
            bool handled = false;
            for (int action : {0,1}) {
                auto event = e->NewObject(key,ctor,action,AKEYCODE_DEL);
                if (!event) return false;
                handled |= e->CallBooleanMethod(widget,send,event);
                if (e->ExceptionCheck()) return false;
            }
            return handled;
        };
        bool ok = dispatch();
        if (e->ExceptionCheck()) { e->ExceptionClear(); ok = false; }
        e->PopLocalFrame(nullptr);
        return ok;
    }
    static int repeat(int fd,int,void* data) {
        auto& self = *static_cast<DeleteRepeat*>(data);
        auto& s = state();
        uint64_t ticks{};
        if (s.fd != fd) return 0;
        if (read(fd,&ticks,sizeof ticks)==sizeof ticks && s.held && now()<self.validUntil &&
            now()-s.start < 4000 && self.erase()) return 1;
        close(fd);
        s.fd = -1;
        return 0;
    }
public:
    void init(JavaVM* machine) { vm = machine; }
    void chatFrame() { validUntil = now()+200; }
    void cancel() { validUntil = 0; }
    void key(int code,bool down) {
        auto& s = state();
        bool del = code == AKEYCODE_DEL && down;
        bool nativeRepeat = s.held && del;
        s.held = del;
        if (s.fd >= 0) {
            ALooper_removeFd(ALooper_forThread(),s.fd);
            close(s.fd);
            s.fd = -1;
        }
        if (!del || nativeRepeat || now()>=validUntil || gettid()!=getpid()) return;
        auto* loop = ALooper_forThread();
        if (!loop) return;
        int fd = timerfd_create(CLOCK_MONOTONIC,TFD_NONBLOCK|TFD_CLOEXEC);
        if (fd < 0) return;
        itimerspec spec{{0,75000000},{0,450000000}};
        if (timerfd_settime(fd,0,&spec,nullptr) ||
            ALooper_addFd(loop,fd,ALOOPER_POLL_CALLBACK,ALOOPER_EVENT_INPUT,repeat,this)!=1) {
            close(fd);
            return;
        }
        s.fd = fd;
        s.start = now();
    }
};
}
