package evga314.bmi;

import android.app.Activity;
import android.content.Intent;
import android.os.Build;
import android.os.SystemClock;
import android.view.InputDevice;
import android.view.MotionEvent;
import android.view.View;
import java.lang.reflect.Field;
import java.lang.ref.WeakReference;
import java.lang.reflect.Method;

public final class BmiTouchBridge implements View.OnTouchListener {
    // 1. ACTION_MOVE filter (active only during unpaused classic PlayLayer) 
    public static volatile boolean dropMove = false;
    public static volatile int droppedCount = 0;

    // 2. Raw Touch Sensor Probe (65536 samples = 5+ sec even at 10000+ Hz polling)
    public static volatile boolean probeActive = false;
    public static volatile boolean probeUsesNanos = false;

    private static final int MAX_SAMPLES = 65536;
    private static final long[] sEventNs = new long[MAX_SAMPLES];
    private static final long[] sRecvNs  = new long[MAX_SAMPLES];
    private static final int[]  sAction  = new int[MAX_SAMPLES]; // 0=DOWN, 1=UP, 2=MOVE, 102=HIST_MOVE
    private static int sSampleCount = 0;
    private static int sEventPackets = 0;
    private static final Object sLock = new Object();

    // 2b. Lightweight Live Gameplay Tap Recorder (DOWN/UP/POINTER_DOWN/POINTER_UP only)
    public static volatile boolean liveTapActive = false;
    private static final int MAX_LIVE_TAPS = 4096;
    private static final long[] sLiveEvNs   = new long[MAX_LIVE_TAPS];
    private static final long[] sLiveRecvNs = new long[MAX_LIVE_TAPS];
    private static final int[]  sLiveAction = new int[MAX_LIVE_TAPS];
    private static int sLiveTapCount = 0;
    private static final Object sLiveLock = new Object();

    // 3. UI-thread attachment & diagnostics state
    public static volatile int applySeq = 0;
    public static volatile boolean bridgeAttached = false;
    public static volatile int unbufferedAppliedCount = 0;
    public static volatile String chainedListenerClass = "";
    public static volatile boolean inspectionRestricted = false;
    public static volatile String lastError = "";

    private static final BmiTouchBridge sInstance = new BmiTouchBridge();
    private volatile View.OnTouchListener mChainedListener = null;
    private static WeakReference<View> sAttachedViewRef = null;

    private static final Method sGetEventTimeNanos;
    private static final Method sGetHistEventTimeNanos;
    private static final Method sRequestUnbuffered;

    static {
        Method mEv = null;
        Method mHist = null;
        if (Build.VERSION.SDK_INT >= 34) {
            try {
                mEv = MotionEvent.class.getMethod("getEventTimeNanos");
                mHist = MotionEvent.class.getMethod("getHistoricalEventTimeNanos", int.class);
            } catch (Throwable ignored) {
                mEv = null;
                mHist = null;
            }
        }
        sGetEventTimeNanos = mEv;
        sGetHistEventTimeNanos = mHist;
        probeUsesNanos = (mEv != null);

        Method mUnbuf = null;
        if (Build.VERSION.SDK_INT >= 30) {
            try {
                mUnbuf = View.class.getMethod("requestUnbufferedDispatch", int.class);
            } catch (Throwable ignored) {
                mUnbuf = null;
            }
        }
        sRequestUnbuffered = mUnbuf;
    }

    public static BmiTouchBridge getInstance() {
        return sInstance;
    }

    private static View.OnTouchListener inspectExistingListener(View view) {
        try {
            Field liField = View.class.getDeclaredField("mListenerInfo");
            liField.setAccessible(true);
            Object li = liField.get(view);
            if (li == null) return null;
            Field otlField = li.getClass().getDeclaredField("mOnTouchListener");
            otlField.setAccessible(true);
            Object existing = otlField.get(li);
            if (existing instanceof View.OnTouchListener) {
                return (View.OnTouchListener) existing;
            }
            return null;
        } catch (Throwable ignored) {
            inspectionRestricted = true;
            return null;
        }
    }

    private static boolean callUnbuffered(View view, int source) {
        if (view == null || sRequestUnbuffered == null) return false;
        try {
            sRequestUnbuffered.invoke(view, Integer.valueOf(source));
            return true;
        } catch (Throwable t) {
            lastError = "requestUnbufferedDispatch: " + t.toString();
            return false;
        }
    }

    // Schedules View mutations strictly on Android UI thread (safe across Android 8..18)
    public static boolean attachAndConfigure(
        final View surfaceView,
        final View decorView,
        final boolean applyUnbuffered,
        final int unbufferedSource
    ) {
        if (surfaceView == null) return false;
        return surfaceView.post(new Runnable() {
            @Override
            public void run() {
                lastError = "";
                inspectionRestricted = false;
                int unbufOk = 0;

                if (applyUnbuffered) {
                    if (decorView != null && callUnbuffered(decorView, unbufferedSource)) {
                        unbufOk++;
                    }
                    if (callUnbuffered(surfaceView, unbufferedSource)) {
                        unbufOk++;
                    }
                }
                unbufferedAppliedCount = unbufOk;

                try {
                    View prevView = (sAttachedViewRef != null) ? sAttachedViewRef.get() : null;
                    if (prevView != surfaceView) {
                        // New SurfaceView instance (Activity recreation) -> drop any stale listener ref
                        sInstance.mChainedListener = null;
                        chainedListenerClass = "";
                        sAttachedViewRef = new WeakReference<View>(surfaceView);
                    }
                    View.OnTouchListener prev = inspectExistingListener(surfaceView);
                    if (prev != null && prev != sInstance) {
                        sInstance.mChainedListener = prev;
                        chainedListenerClass = prev.getClass().getName();
                    } else if (prev == null && !inspectionRestricted) {
                        sInstance.mChainedListener = null;
                        chainedListenerClass = "";
                    }
                    surfaceView.setOnTouchListener(sInstance);
                    bridgeAttached = true;
                } catch (Throwable t) {
                    bridgeAttached = false;
                    lastError = "setOnTouchListener: " + t.toString();
                }

                applySeq++;
            }
        });
    }

    public static void startProbe() {
        synchronized (sLock) {
            sSampleCount = 0;
            sEventPackets = 0;
            probeActive = true;
        }
    }

    public static void stopProbe() {
        synchronized (sLock) {
            probeActive = false;
        }
    }

    public static int getSampleCount() {
        synchronized (sLock) {
            return sSampleCount;
        }
    }

    public static int getEventPackets() {
        synchronized (sLock) {
            return sEventPackets;
        }
    }

    public static long[] copyEventNs() {
        synchronized (sLock) {
            long[] out = new long[sSampleCount];
            System.arraycopy(sEventNs, 0, out, 0, sSampleCount);
            return out;
        }
    }

    public static long[] copyRecvNs() {
        synchronized (sLock) {
            long[] out = new long[sSampleCount];
            System.arraycopy(sRecvNs, 0, out, 0, sSampleCount);
            return out;
        }
    }

    public static int[] copyActions() {
        synchronized (sLock) {
            int[] out = new int[sSampleCount];
            System.arraycopy(sAction, 0, out, 0, sSampleCount);
            return out;
        }
    }

    public static void startLiveTapCapture() {
        synchronized (sLiveLock) {
            sLiveTapCount = 0;
            liveTapActive = true;
        }
    }

    public static void stopLiveTapCapture() {
        synchronized (sLiveLock) {
            liveTapActive = false;
        }
    }

    public static long[] copyLiveEventNs() {
        synchronized (sLiveLock) {
            long[] out = new long[sLiveTapCount];
            System.arraycopy(sLiveEvNs, 0, out, 0, sLiveTapCount);
            return out;
        }
    }

    public static long[] copyLiveRecvNs() {
        synchronized (sLiveLock) {
            long[] out = new long[sLiveTapCount];
            System.arraycopy(sLiveRecvNs, 0, out, 0, sLiveTapCount);
            return out;
        }
    }

    public static int[] copyLiveActions() {
        synchronized (sLiveLock) {
            int[] out = new int[sLiveTapCount];
            System.arraycopy(sLiveAction, 0, out, 0, sLiveTapCount);
            return out;
        }
    }

    private static long readEventTimeNs(MotionEvent ev) {
        if (sGetEventTimeNanos != null) {
            try {
                return ((Long) sGetEventTimeNanos.invoke(ev)).longValue();
            } catch (Throwable ignored) {
            }
        }
        return ev.getEventTime() * 1_000_000L;
    }

    private static long readHistEventTimeNs(MotionEvent ev, int idx) {
        if (sGetHistEventTimeNanos != null) {
            try {
                return ((Long) sGetHistEventTimeNanos.invoke(ev, Integer.valueOf(idx))).longValue();
            } catch (Throwable ignored) {
            }
        }
        return ev.getHistoricalEventTime(idx) * 1_000_000L;
    }

    // Synthetic Touch Injector (non-root engine test, computes live View pixels on UI thread)
    public static boolean injectTouch(
        final View view,
        final int action,
        final float normX,
        final float normY,
        final long downTimeMs,
        final long eventTimeMs
    ) {
        if (view == null) return false;
        return view.post(new Runnable() {
            @Override
            public void run() {
                int w = view.getWidth();
                int h = view.getHeight();
                if (w <= 0 || h <= 0) return;
                float x = w * normX;
                float y = h * normY;
                long dt = (downTimeMs > 0) ? downTimeMs : SystemClock.uptimeMillis();
                long et = (eventTimeMs > 0) ? eventTimeMs : SystemClock.uptimeMillis();
                MotionEvent ev = MotionEvent.obtain(dt, et, action, x, y, 0);
                if (ev != null) {
                    try {
                        ev.setSource(InputDevice.SOURCE_TOUCHSCREEN);
                        view.dispatchTouchEvent(ev);
                    } finally {
                        ev.recycle();
                    }
                }
            }
        });
    }

    // Multitouch Synthetic Injector for 2P Wave Test (ACTION_DOWN / POINTER_DOWN / POINTER_UP / UP)
    public static boolean injectMultiTouch(
        final View view,
        final int action,
        final int pointerCount,
        final int[] pointerIds,
        final float[] normXs,
        final float[] normYs,
        final long downTimeMs,
        final long eventTimeMs
    ) {
        if (view == null || pointerCount <= 0 || pointerIds == null || normXs == null || normYs == null) {
            return false;
        }
        final int count = Math.min(pointerCount, Math.min(pointerIds.length, Math.min(normXs.length, normYs.length)));
        final int[] idsCopy = new int[count];
        final float[] xsCopy = new float[count];
        final float[] ysCopy = new float[count];
        System.arraycopy(pointerIds, 0, idsCopy, 0, count);
        System.arraycopy(normXs, 0, xsCopy, 0, count);
        System.arraycopy(normYs, 0, ysCopy, 0, count);

        return view.post(new Runnable() {
            @Override
            public void run() {
                int w = view.getWidth();
                int h = view.getHeight();
                if (w <= 0 || h <= 0) return;
                long dt = (downTimeMs > 0) ? downTimeMs : SystemClock.uptimeMillis();
                long et = (eventTimeMs > 0) ? eventTimeMs : SystemClock.uptimeMillis();
                MotionEvent.PointerProperties[] props = new MotionEvent.PointerProperties[count];
                MotionEvent.PointerCoords[] coords = new MotionEvent.PointerCoords[count];
                for (int i = 0; i < count; i++) {
                    props[i] = new MotionEvent.PointerProperties();
                    props[i].id = idsCopy[i];
                    props[i].toolType = MotionEvent.TOOL_TYPE_FINGER;
                    coords[i] = new MotionEvent.PointerCoords();
                    coords[i].x = w * xsCopy[i];
                    coords[i].y = h * ysCopy[i];
                    coords[i].pressure = 1.0f;
                    coords[i].size = 1.0f;
                }
                MotionEvent ev = MotionEvent.obtain(
                    dt, et, action, count, props, coords,
                    0, 0, 1.0f, 1.0f, 0, 0, InputDevice.SOURCE_TOUCHSCREEN, 0
                );
                if (ev != null) {
                    try {
                        view.dispatchTouchEvent(ev);
                    } finally {
                        ev.recycle();
                    }
                }
            }
        });
    }

    // Opens native Android Share Sheet (Intent.ACTION_SEND, text/plain) on UI thread (API 23-36, zero permissions) 
    public static boolean shareText(final Activity activity, final String title, final String text) {
        if (activity == null || text == null) return false;
        activity.runOnUiThread(new Runnable() {
            @Override
            public void run() {
                try {
                    Intent sendIntent = new Intent(Intent.ACTION_SEND);
                    sendIntent.setType("text/plain");
                    sendIntent.putExtra(Intent.EXTRA_SUBJECT, (title != null) ? title : "Better Mobile Input Report");
                    sendIntent.putExtra(Intent.EXTRA_TEXT, text);
                    Intent chooser = Intent.createChooser(sendIntent, (title != null) ? title : "Share report");
                    activity.startActivity(chooser);
                } catch (Throwable t) {
                    lastError = "shareText: " + t.toString();
                }
            }
        });
        return true;
    }

    @Override
    public boolean onTouch(View v, MotionEvent event) {
        if (event == null) return false;
        int action = event.getActionMasked();

        if (probeActive) {
            long recvNs = System.nanoTime();
            int hist = event.getHistorySize();
            synchronized (sLock) {
                // Stop both packet and sample counters once buffer is full so batchRatio stays >= 1.0
                if (probeActive && sSampleCount < MAX_SAMPLES) {
                    sEventPackets++;
                    for (int i = 0; i < hist && sSampleCount < MAX_SAMPLES; i++) {
                        sEventNs[sSampleCount] = readHistEventTimeNs(event, i);
                        sRecvNs[sSampleCount]  = recvNs;
                        sAction[sSampleCount]  = 102; // historical MOVE
                        sSampleCount++;
                    }
                    if (sSampleCount < MAX_SAMPLES) {
                        sEventNs[sSampleCount] = readEventTimeNs(event);
                        sRecvNs[sSampleCount]  = recvNs;
                        sAction[sSampleCount]  = action;
                        sSampleCount++;
                    }
                }
            }
            View.OnTouchListener chained = mChainedListener;
            return (chained != null) && chained.onTouch(v, event);
        }

        if (liveTapActive &&
            (action == MotionEvent.ACTION_DOWN ||
             action == MotionEvent.ACTION_UP ||
             action == MotionEvent.ACTION_POINTER_DOWN ||
             action == MotionEvent.ACTION_POINTER_UP)) {
            long recvNs = System.nanoTime();
            long evNs   = readEventTimeNs(event);
            synchronized (sLiveLock) {
                if (liveTapActive && sLiveTapCount < MAX_LIVE_TAPS) {
                    sLiveEvNs[sLiveTapCount]   = evNs;
                    sLiveRecvNs[sLiveTapCount] = recvNs;
                    sLiveAction[sLiveTapCount] = action;
                    sLiveTapCount++;
                }
            }
        }

        if (dropMove && action == MotionEvent.ACTION_MOVE) {
            droppedCount++;
            return true;
        }

        View.OnTouchListener chained = mChainedListener;
        return (chained != null) && chained.onTouch(v, event);
    }
}
