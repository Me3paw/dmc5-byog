package io.github.dmc5byog.player;

import android.hardware.input.InputManager;
import android.os.SystemClock;
import android.util.Log;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import java.io.File;
import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.StandardCopyOption;

final class Pad implements InputManager.InputDeviceListener {
    private static native long open(String path);
    private static native void close(long handle);
    private static native void write(long handle,boolean reset,long time,int buttons,int lt,int rt,int lx,int ly,int rx,int ry);
    private static final int NONE=Integer.MIN_VALUE;
    private final InputManager inputs;
    private long link;
    private int device=NONE,buttons,hat,lx,ly,rx,ry,lt,rt;
    private boolean l2,r2,focused;
    private InputDevice info;

    Pad(InputManager manager,File dir) throws IOException {
        inputs=manager;
        Files.createDirectories(dir.toPath());
        File part=new File(dir,"pad.new");
        Files.deleteIfExists(part.toPath());
        link=open(part.getAbsolutePath());
        if(link==0) throw new IOException("Controller link unavailable");
        try {
            Files.move(part.toPath(),new File(dir,"pad.bin").toPath(),StandardCopyOption.ATOMIC_MOVE,StandardCopyOption.REPLACE_EXISTING);
        } catch(IOException e) {
            close(link);
            link=0;
            throw e;
        }
        inputs.registerInputDeviceListener(this,null);
    }
    void shutdown() {
        inputs.unregisterInputDeviceListener(this);
        clear();
        if(link!=0) close(link);
        link=0;
    }
    void focus(boolean value) {
        focused=value;
        if(!value) clear();
    }
    private void clear() {
        buttons=hat=lx=ly=rx=ry=lt=rt=0;
        l2=r2=false;
        info=null;
        device=NONE;
        if(link!=0) write(link,true,SystemClock.uptimeMillis(),0,0,0,0,0,0,0);
    }
    @Override public void onInputDeviceAdded(int id) {}
    @Override public void onInputDeviceChanged(int id) { if(id==device) clear(); }
    @Override public void onInputDeviceRemoved(int id) { if(id==device) clear(); }
    private boolean accept(int id) {
        if(link==0 || !focused) return false;
        if(device!=NONE && device!=id && device>0) return false;
        if(device!=id) {
            if(device!=NONE) clear();
            device=id;
            info=inputs.getInputDevice(id);
            Log.i("HOM25Live","controller device "+id);
        }
        return true;
    }
    private void send(long time) {
        write(link,false,time,buttons|hat,l2?255:lt,r2?255:rt,lx,ly,rx,ry);
    }
    static int mask(int key) {
        switch(key) {
        case KeyEvent.KEYCODE_DPAD_UP: return 1;
        case KeyEvent.KEYCODE_DPAD_DOWN: return 2;
        case KeyEvent.KEYCODE_DPAD_LEFT: return 4;
        case KeyEvent.KEYCODE_DPAD_RIGHT: return 8;
        case KeyEvent.KEYCODE_BUTTON_START: return 16;
        case KeyEvent.KEYCODE_BUTTON_SELECT: case KeyEvent.KEYCODE_BACK: return 32;
        case KeyEvent.KEYCODE_BUTTON_THUMBL: return 64;
        case KeyEvent.KEYCODE_BUTTON_THUMBR: return 128;
        case KeyEvent.KEYCODE_BUTTON_L1: return 256;
        case KeyEvent.KEYCODE_BUTTON_R1: return 512;
        case KeyEvent.KEYCODE_BUTTON_A: return 4096;
        case KeyEvent.KEYCODE_BUTTON_B: return 8192;
        case KeyEvent.KEYCODE_BUTTON_X: return 16384;
        case KeyEvent.KEYCODE_BUTTON_Y: return 32768;
        default: return 0;
        }
    }
    boolean key(KeyEvent e) {
        int key=e.getKeyCode(),bit=mask(key),id=e.getDeviceId();
        if(bit==0 && key!=KeyEvent.KEYCODE_BUTTON_L2 && key!=KeyEvent.KEYCODE_BUTTON_R2) return false;
        if(!e.isFromSource(InputDevice.SOURCE_GAMEPAD) && !e.isFromSource(InputDevice.SOURCE_JOYSTICK)) {
            InputDevice d=e.getDevice();
            if(d==null || !(d.supportsSource(InputDevice.SOURCE_GAMEPAD) || d.supportsSource(InputDevice.SOURCE_JOYSTICK))) return false;
        }
        if(e.getAction()==KeyEvent.ACTION_MULTIPLE || !accept(id)) return false;
        boolean down=e.getAction()==KeyEvent.ACTION_DOWN && !e.isCanceled();
        if(down && e.getRepeatCount()!=0) return true;
        if(key==KeyEvent.KEYCODE_BUTTON_L2) l2=down;
        else if(key==KeyEvent.KEYCODE_BUTTON_R2) r2=down;
        else if(down) buttons|=bit;
        else buttons&=~bit;
        send(e.getEventTime());
        return true;
    }
    private InputDevice.MotionRange range(int axis) {
        if(info==null) return null;
        InputDevice.MotionRange r=info.getMotionRange(axis,InputDevice.SOURCE_JOYSTICK);
        return r==null ? info.getMotionRange(axis) : r;
    }
    private int axis(MotionEvent e,int id,boolean flip) {
        InputDevice.MotionRange r=range(id);
        float f=e.getAxisValue(id),flat=.07f;
        if(r!=null && r.getRange()>0) {
            f=(f-r.getMin())*2/r.getRange()-1;
            flat=Math.max(flat,2*r.getFlat()/r.getRange());
        }
        if(Math.abs(f)<=flat) return 0;
        f=Math.max(-1,Math.min(1,flip?-f:f));
        return Math.round(f*(f<0?32768:32767));
    }
    private int trigger(MotionEvent e,int id) {
        InputDevice.MotionRange r=range(id);
        float f=e.getAxisValue(id);
        if(r!=null && r.getRange()>0) f=(f-r.getMin())/r.getRange();
        return Math.round(Math.max(0,Math.min(1,f))*255);
    }
    boolean motion(MotionEvent e) {
        if(!e.isFromSource(InputDevice.SOURCE_JOYSTICK) || !accept(e.getDeviceId())) return false;
        if(e.getActionMasked()==MotionEvent.ACTION_CANCEL) { clear(); return true; }
        if(e.getActionMasked()!=MotionEvent.ACTION_MOVE) return false;
        lx=axis(e,MotionEvent.AXIS_X,false);
        ly=axis(e,MotionEvent.AXIS_Y,true);
        boolean alt=range(MotionEvent.AXIS_RX)!=null && range(MotionEvent.AXIS_RY)!=null
            && (range(MotionEvent.AXIS_Z)==null || range(MotionEvent.AXIS_RZ)==null);
        rx=axis(e,alt?MotionEvent.AXIS_RX:MotionEvent.AXIS_Z,false);
        ry=axis(e,alt?MotionEvent.AXIS_RY:MotionEvent.AXIS_RZ,true);
        lt=Math.max(trigger(e,MotionEvent.AXIS_LTRIGGER),trigger(e,MotionEvent.AXIS_BRAKE));
        rt=Math.max(trigger(e,MotionEvent.AXIS_RTRIGGER),trigger(e,MotionEvent.AXIS_GAS));
        float x=e.getAxisValue(MotionEvent.AXIS_HAT_X),y=e.getAxisValue(MotionEvent.AXIS_HAT_Y);
        hat=(x<-.5?4:x>.5?8:0)|(y<-.5?1:y>.5?2:0);
        send(e.getEventTime());
        return true;
    }
}
