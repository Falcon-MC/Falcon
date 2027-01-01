package surface;

import falcon.api.event.BlockPreExplodeEvent;
import falcon.api.event.EntityDamageEvent;
import falcon.api.event.EntityPreExplodeEvent;
import falcon.api.event.EntityShootBowEvent;
import falcon.api.event.Event;
import falcon.api.event.EventPriority;
import falcon.api.event.PlayerJoinEvent;
import falcon.api.event.PlayerLoginAttemptEvent;
import falcon.api.event.PlayerQuitEvent;
import java.lang.reflect.Field;
import java.lang.reflect.InvocationTargetException;
import java.lang.reflect.Method;
import java.lang.reflect.Modifier;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Base64;
import java.util.HashMap;
import java.util.List;
import java.util.Map;
import java.util.Optional;

/** Reads everything each event offers, and writes back what it read where the event can be changed. */
final class EventMirror {
    private static final int ENOUGH = 20;

    private final SurfacePlugin mPlugin;
    private final List<String> mProblems = new ArrayList<>();
    private final Map<Class<?>, Integer> mHeard = new HashMap<>();
    private boolean mLeaves;

    EventMirror(SurfacePlugin plugin) {
        mPlugin = plugin;
    }

    List<String> problems() {
        List<String> found = new ArrayList<>(mProblems);
        mProblems.clear();
        mHeard.clear();
        return found;
    }

    /** Leaves something of its own in the events that can keep it. */
    void leave() {
        mLeaves = true;
    }

    void listen() throws ReflectiveOperationException {
        Class<?> types = Class.forName("falcon.api.event.EventType", true, Event.class.getClassLoader());
        Field field = types.getDeclaredField("TYPES");
        field.setAccessible(true);
        for (Object type : ((Map<?, ?>) field.get(null)).keySet()) {
            Class<? extends Event> event = ((Class<?>) type).asSubclass(Event.class);
            if (event.getSimpleName().equals("CustomEvent")) {
                continue;
            }
            if (mPlugin.events().on(event, this::hear, EventPriority.LOWEST) == 0) {
                throw new IllegalStateException(event.getSimpleName() + " was refused");
            }
        }
        if (mPlugin.services().on("surface:news", this::hear, EventPriority.LOWEST) == 0) {
            throw new IllegalStateException("the news were refused");
        }
    }

    private void hear(Event event) {
        Class<?> type = event.getClass();
        if (mHeard.merge(type, 1, Integer::sum) > ENOUGH) {
            return;
        }
        for (Method method : type.getMethods()) {
            if (method.getDeclaringClass() == Object.class || Modifier.isStatic(method.getModifiers())
                    || method.getName().equals("cancel") || method.getName().equals("requireAuthentication")) {
                continue;
            }
            try {
                method.setAccessible(true);
                if (method.getParameterCount() == 0) {
                    Object value = method.invoke(event);
                    if (value == null) {
                        mProblems.add(type.getSimpleName() + "." + method.getName() + " gave null");
                    }
                } else if (method.getName().equals("packData")) {
                    method.invoke(event, 0);
                }
            } catch (InvocationTargetException exception) {
                mProblems.add(type.getSimpleName() + "." + method.getName() + " threw " + exception.getCause());
            } catch (ReflectiveOperationException exception) {
                mProblems.add(type.getSimpleName() + "." + method.getName() + ": " + exception);
            }
        }
        writeBack(event);
        writeMore(event);
    }

    private static boolean isDefaultMessage(Event event) {
        return event instanceof PlayerJoinEvent join && join.messageIsDefault()
                || event instanceof PlayerQuitEvent quit && quit.messageIsDefault();
    }

    // what no getter gives in the form the setter takes
    private void writeMore(Event event) {
        if (event instanceof EntityDamageEvent damage) {
            damage.knockback().ifPresent(push -> damage.setKnockback(push.horizontal(), push.vertical()));
        } else if (event instanceof EntityPreExplodeEvent explosion) {
            explosion.setOptions("{}");
        } else if (event instanceof BlockPreExplodeEvent explosion) {
            explosion.setOptions("{}");
        } else if (event instanceof EntityShootBowEvent shot) {
            shot.setReplacement("");
        } else if (mLeaves && event instanceof PlayerJoinEvent join) {
            join.setMessage("welcome from Java");
        } else if (mLeaves && event instanceof PlayerQuitEvent quit) {
            quit.setMessage("bye from Java");
        } else if (mLeaves && event instanceof PlayerLoginAttemptEvent attempt
                && attempt.identity().contains(
                        Base64.getEncoder().encodeToString("Stranger".getBytes(StandardCharsets.UTF_8)))) {
            attempt.requireAuthentication();
        }
    }

    // setAmount(amount()) and the like: the event stays as it was
    private void writeBack(Event event) {
        for (Method setter : event.getClass().getMethods()) {
            if (!setter.getName().startsWith("set") || setter.getParameterCount() != 1) {
                continue;
            }
            // the message of the game itself is no text to give back
            if (setter.getName().equals("setMessage") && isDefaultMessage(event)) {
                continue;
            }
            String name = Character.toLowerCase(setter.getName().charAt(3)) + setter.getName().substring(4);
            Object value = null;
            for (String getter : List.of(name, "is" + setter.getName().substring(3))) {
                try {
                    Method read = event.getClass().getMethod(getter);
                    read.setAccessible(true);
                    value = read.invoke(event);
                } catch (ReflectiveOperationException ignored) {
                    continue;
                }
                break;
            }
            if (value instanceof Optional<?> optional) {
                value = optional.orElse(null);
            }
            if (value == null) {
                continue;
            }
            try {
                setter.setAccessible(true);
                setter.invoke(event, value);
            } catch (IllegalArgumentException ignored) {
                // another type than the getter's: the checks set it by hand
            } catch (ReflectiveOperationException exception) {
                mProblems.add(
                        event.getClass().getSimpleName() + "." + setter.getName() + " threw " + exception.getCause());
            }
        }
    }
}
