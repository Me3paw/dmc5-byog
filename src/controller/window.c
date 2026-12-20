#include "../out.h"

static int fix, key, hold=260;
static int number(const char *name) {
    char buf[32];
    DWORD len=GetEnvironmentVariableA(name,buf,sizeof(buf));
    int n=0;
    if (len>=sizeof(buf)) return 0;
    for (DWORD i=0;i<len;i++) n=n*10+buf[i]-'0';
    return n;
}
static void press(HWND hwnd, int release) {
    INPUT in = {0};
    in.type=INPUT_KEYBOARD;
    in.ki.wVk=key;
    in.ki.wScan=MapVirtualKeyA(key,MAPVK_VK_TO_VSC);
    in.ki.dwFlags=release ? KEYEVENTF_KEYUP : 0;
    if (key==1 || key==2) {
        in=(INPUT){0};
        in.type=INPUT_MOUSE;
        in.mi.dwFlags=key==1 ? (release ? MOUSEEVENTF_LEFTUP : MOUSEEVENTF_LEFTDOWN)
                             : (release ? MOUSEEVENTF_RIGHTUP : MOUSEEVENTF_RIGHTDOWN);
    }
    value("SendInput=",SendInput(1,&in,sizeof(in)));
    if (GetAsyncKeyState(key)&0x8000) say("HOM25 key held\n");
    if (number("POST")) PostMessageA(hwnd,release ? WM_KEYUP : WM_KEYDOWN,key,1|(in.ki.wScan<<16)|(release?0xc0000000:0));
}
static BOOL CALLBACK inspect(HWND h, LPARAM arg) {
    DWORD pid=0;
    GetWindowThreadProcessId(h,&pid);
    if (pid != 32) return TRUE;
    RECT r={0};
    char buf[512]={0};
    GetClassNameA(h,buf,sizeof(buf));
    say("HOM25 window ");
    say(buf);
    say("\n");
    GetClientRect(h,&r);
    value("handle=",(DWORD)(UINT_PTR)h);
    value("style=",(DWORD)GetWindowLongA(h,GWL_STYLE));
    value("width=",r.right);
    value("height=",r.bottom);
    if (key && buf[0]=='v' && buf[1]=='i' && buf[2]=='a' && !buf[3]) {
        SetForegroundWindow(h);
        if (key==300) {
            key=VK_LCONTROL;
            press(h,0);
            Sleep(1200);
            key='W';
            press(h,0);
            Sleep(hold);
            press(h,1);
            key=VK_LCONTROL;
            press(h,1);
        } else if (key==302 || key==303 || key==304) {
            int guide=key==303, slow=key==304;
            if (guide) {
                key=VK_LCONTROL;
                press(h,0);
                Sleep(1200);
            }
            key='W';
            press(h,0);
            Sleep(hold);
            key=VK_SPACE;
            for (int i=0;i<3;i++) {
                press(h,0);
                Sleep(slow ? 365 : 175);
                press(h,1);
                Sleep(slow ? 240 + i*105 : 205);
                press(h,0);
                Sleep(slow ? 525 : 225);
                press(h,1);
                Sleep(slow ? 870 : 650);
            }
            key='W';
            press(h,1);
            if (guide) {
                key=VK_LCONTROL;
                press(h,1);
            }
        } else if (key==301) {
            key=2;
            for (int i=0;i<hold/500;i++) {
                press(h,0);
                Sleep(160);
                press(h,1);
                Sleep(340);
            }
        } else {
            press(h,0);
            Sleep(hold);
            press(h,1);
        }
    }
    if (fix && (IsWindowVisible(h) || IsIconic(h)) && !(GetWindowLongA(h,GWL_STYLE)&WS_CHILD)) {
        ShowWindowAsync(h,SW_RESTORE);
        SetWindowPos(h,HWND_TOP,0,0,960,544,SWP_ASYNCWINDOWPOS | SWP_SHOWWINDOW);
        SetForegroundWindow(h);
        say("HOM25 restore\n");
    }
    return TRUE;
}

void entry(void) {
    char tmp[64];
    fix=GetEnvironmentVariableA("HOM25_RESTORE",tmp,sizeof(tmp)) != 0;
    key=number("KEY");
    if (number("HOLD")) hold=number("HOLD");
    value("foreground=",(DWORD)(UINT_PTR)GetForegroundWindow());
    if (!EnumWindows(inspect,0)) fail("EnumWindows=",GetLastError());
    ExitProcess(0);
}
