package io.github.dmc5byog.player;

import android.app.Activity;
import android.os.Bundle;
import android.os.SystemClock;
import android.util.Log;
import android.view.Gravity;
import android.view.MotionEvent;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.KeyEvent;
import android.hardware.input.InputManager;
import android.view.WindowManager;
import android.widget.FrameLayout;
import android.widget.TextView;
import java.io.File;
import java.io.InputStream;
import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.StandardCopyOption;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.atomic.AtomicBoolean;

public final class Player extends Activity implements SurfaceHolder.Callback {
    static { System.loadLibrary("hom25view"); }
    private static native long create(Surface surface, String path);
    private static native int draw(long view);
    private static native void release(long view);
    private final ExecutorService output=Executors.newSingleThreadExecutor();
    private Pad pad;
    private final AtomicBoolean launched=new AtomicBoolean();
    private volatile int epoch;
    private volatile boolean closed;
    private volatile Process child;
    private File root,live;
    private TextView label;
    private SurfaceView view;
    private static final String TAG="HOM25Live";

    private void hideBars() {
        getWindow().getDecorView().setSystemUiVisibility(5894);
    }
    @Override public void onWindowFocusChanged(boolean focused) {
        super.onWindowFocusChanged(focused);
        if(focused) hideBars();
        if(pad!=null) pad.focus(focused);
    }
    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        root=new File(getFilesDir(),"ec25/wine01");
        live=new File(root,"live");
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        hideBars();
        FrameLayout page=new FrameLayout(this);
        page.setBackgroundColor(0xff000000);
        view=new SurfaceView(this);
        page.addView(view,new FrameLayout.LayoutParams(-1,-1,Gravity.CENTER));
        page.addOnLayoutChangeListener((v,l,t,r,b,ol,ot,or,ob)->{
            int w=r-l,h=b-t;
            if(w<=0 || h<=0) return;
            int width=Math.min(w,h*960/544);
            int height=width*544/960;
            if(width!=view.getLayoutParams().width || height!=view.getLayoutParams().height)
                view.setLayoutParams(new FrameLayout.LayoutParams(width,height,Gravity.CENTER));
        });
        label=new TextView(this);
        label.setGravity(Gravity.CENTER);
        label.setTextSize(16);
        label.setTextColor(0xffdfebed);
        label.setText("Starting Devil May Cry 5…");
        page.addView(label,new FrameLayout.LayoutParams(-1,-1));
        try {
            if(!new File(root,"ready").isFile()) throw new IOException("Finish the ADB installation before starting the game.");
            pad=new Pad(getSystemService(InputManager.class),live);
            view.getHolder().addCallback(this);
        } catch(IOException e) {
            label.setText(e.getMessage());
        }
        setContentView(page);
    }
    private void message(String text) { runOnUiThread(()->label.setText(text)); }
    private void unpack(String name) throws IOException {
        File dest=new File(name.endsWith(".dll")?new File(root,"game"):live,name);
        File part=new File(live,name+".new");
        try(InputStream stream=getAssets().open(name)) {
            Files.copy(stream,part.toPath(),StandardCopyOption.REPLACE_EXISTING);
        }
        Files.move(part.toPath(),dest.toPath(),StandardCopyOption.REPLACE_EXISTING);
    }
    private void begin(String socket) throws IOException {
        if(!new File(root,"ready").isFile() || !new File(root,"game/DevilMayCry5.exe").isFile() || !new File(root,"game/re_chunk_000.pak").isFile())
            throw new IOException("Prepared files missing");
        for(String name:new String[]{"run.sh","prepare.sh","addresses.bin","fex-arm64.bin","fexofc.exe","key.sh","stop.sh","libvulkan.so.1","xinput1_3.dll","dxgi.dll","d3d11.dll"}) unpack(name);
        String mode="game";
        ProcessBuilder pb=new ProcessBuilder("/system/bin/sh","live/run.sh",mode);
        pb.environment().put("HOM25_SCREEN",socket);
        pb.environment().put("HOM25_NATIVE",getApplicationInfo().nativeLibraryDir);
        pb.directory(root).redirectErrorStream(true).redirectOutput(new File(live,"launch.log"));
        child=pb.start();
        Process p=child;
        new Thread(()->{
            try {
                int rc=p.waitFor();
                Log.i(TAG,"exit "+rc);
                if(!closed) message(rc==0 ? "" : "Game stopped ("+rc+")");
            } catch(InterruptedException ignored) { Thread.currentThread().interrupt(); }
        },"hom25-wait").start();
    }
    @Override public void surfaceCreated(SurfaceHolder holder) {
        int generation=++epoch;
        output.execute(()->{
            long handle=0;
            try {
                if(!live.isDirectory() && !live.mkdirs()) throw new IOException("No runtime directory");
                String socket=new File(live,"display").getAbsolutePath();
                handle=create(holder.getSurface(),socket);
                if(handle==0) throw new IOException("Display unavailable");
                if(closed || generation!=epoch) return;
                if(launched.compareAndSet(false,true)) begin(socket);
                int frames=0,errors=0;
                while(!closed && generation==epoch && holder.getSurface().isValid()) {
                    int rc=draw(handle);
                    if(rc<0) {
                        if(++errors==10) throw new IOException("Surface unavailable");
                        SystemClock.sleep(30);
                    }
                    if(rc!=1) continue;
                    errors=0;
                    if(++frames==1) message("");
                    if(frames==1 || frames%300==0) Log.i(TAG,"posted "+frames);
                }
            } catch(Exception e) {
                Log.e(TAG,"screen",e);
                message(e.getMessage());
            } finally {
                if(handle!=0) release(handle);
            }
        });
    }
    @Override public void surfaceChanged(SurfaceHolder holder,int format,int w,int h) {}
    @Override public void surfaceDestroyed(SurfaceHolder holder) { ++epoch; }
    @Override public boolean dispatchKeyEvent(KeyEvent e) {
        return (pad!=null && pad.key(e)) || super.dispatchKeyEvent(e);
    }
    @Override public boolean dispatchGenericMotionEvent(MotionEvent e) {
        return (pad!=null && pad.motion(e)) || super.dispatchGenericMotionEvent(e);
    }
    @Override protected void onPause() {
        if(pad!=null) pad.focus(false);
        super.onPause();
    }
    @Override protected void onResume() {
        super.onResume();
        if(pad!=null) pad.focus(hasWindowFocus());
    }
    @Override protected void onStop() {
        super.onStop();
        if(!isChangingConfigurations()) {
            closed=true;
            try {
                if(child!=null && child.isAlive()) new ProcessBuilder("/system/bin/sh","live/stop.sh")
                    .directory(root).redirectErrorStream(true).redirectOutput(new File(live,"stop.log")).start();
            } catch(IOException e) { Log.e(TAG,"stop",e); }
            if(!isFinishing()) finish();
        }
    }
    @Override protected void onDestroy() {
        closed=true;
        output.shutdown();
        if(pad!=null) pad.shutdown();
        super.onDestroy();
    }
}
