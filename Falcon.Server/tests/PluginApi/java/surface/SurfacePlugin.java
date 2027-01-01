package surface;

import falcon.api.Level;
import falcon.api.Plugin;
import falcon.api.internal.Interop;
import falcon.api.internal.NativeApi;
import java.lang.foreign.MemorySegment;
import java.lang.reflect.Constructor;
import java.lang.reflect.Field;
import java.util.ArrayList;
import java.util.List;
import java.util.Objects;

/** Does what PluginApiJavaTests.cpp asks for by name, and answers with what went wrong. */
public final class SurfacePlugin extends Plugin {
    interface Step {
        void run() throws Exception;
    }

    private final List<String> mProblems = new ArrayList<>();
    private final Checks mChecks = new Checks(this);
    private final EventMirror mMirror = new EventMirror(this);

    @Override
    public boolean onEnable() {
        return services().provide("surface:java", request -> {
            mProblems.clear();
            try {
                if (request.startsWith("table ")) {
                    count(Long.parseLong(request.substring(6)));
                } else if (request.equals("listen")) {
                    mMirror.listen();
                } else if (request.equals("leave")) {
                    mMirror.leave();
                } else if (request.equals("heard")) {
                    mProblems.addAll(mMirror.problems());
                } else {
                    mChecks.run(request);
                }
            } catch (Throwable throwable) {
                StackTraceElement[] trace = throwable.getStackTrace();
                String where = "";
                for (int index = 0; index < Math.min(6, trace.length); index++) {
                    where += " < " + trace[index];
                }
                mProblems.add(throwable + where);
            }
            return String.join("; ", mProblems);
        });
    }

    void check(String what, boolean right) {
        if (!right) {
            mProblems.add(what);
        }
    }

    void is(String what, Object actual, Object expected) {
        boolean same = actual instanceof Number && expected instanceof Number
                ? Math.abs(((Number) actual).doubleValue() - ((Number) expected).doubleValue()) < 1e-3
                : Objects.equals(actual, expected);
        check(what + ": " + actual + " instead of " + expected, same);
    }

    Level world() {
        return server().level(falcon.api.Dimension.OVERWORLD).orElseThrow();
    }

    // from now on through the table that counts the calls
    private static void count(long address) throws ReflectiveOperationException {
        Constructor<NativeApi> constructor = NativeApi.class.getDeclaredConstructor(MemorySegment.class);
        constructor.setAccessible(true);
        Field field = Interop.class.getDeclaredField("sApi");
        field.setAccessible(true);
        field.set(null, constructor.newInstance(MemorySegment.ofAddress(address).reinterpret(1 << 16)));
    }
}
