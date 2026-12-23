import com.luka.carplay.connectivity.CarPlaySettingsUi;
import com.luka.carplay.input.ConsoleKeyCarPlay;
import com.luka.carplay.tt.TtKeys;
import com.luka.carplay.tt.TtSettings;
import java.io.File;

/* TT console keys: stock with the switch off, shortcuts with it on, no "media:" URL (the TT has
 * no hook to fill it in), and the settings class really asks TtKeys. */
public final class TtKeysTest {
    private static void check(int key, int action) {
        if (TtKeys.action(key) != action || CarPlaySettingsUi.keyAction(key) != action)
            throw new AssertionError(ConsoleKeyCarPlay.keyName(key) + ": " + TtKeys.action(key) + "/"
                + CarPlaySettingsUi.keyAction(key) + " instead of " + action);
    }

    public static void main(String[] args) throws Exception {
        File dir = File.createTempFile("tt-keys", null);
        if (!dir.delete()) throw new AssertionError("dir");
        TtSettings.setDir(dir.getPath());
        for (int round = 0; round < 2; round++) {
            if (!TtSettings.set(TtSettings.KEYS, true)) throw new AssertionError("on");
            check(ConsoleKeyCarPlay.KEY_NAV, ConsoleKeyCarPlay.ACTION_MAPS);
            check(ConsoleKeyCarPlay.KEY_MEDIA, ConsoleKeyCarPlay.ACTION_NOWPLAYING);
            check(ConsoleKeyCarPlay.KEY_TEL, ConsoleKeyCarPlay.ACTION_PHONE);
            check(ConsoleKeyCarPlay.KEY_RADIO, ConsoleKeyCarPlay.ACTION_OFF);
            check(ConsoleKeyCarPlay.KEY_MENU, ConsoleKeyCarPlay.ACTION_OFF);
            check(ConsoleKeyCarPlay.KEY_BACK, ConsoleKeyCarPlay.ACTION_OFF);
            if (TtSettings.set(TtSettings.KEYS, false)) throw new AssertionError("off");
            for (int k = -1; k <= ConsoleKeyCarPlay.KEY_COUNT; k++) check(k, ConsoleKeyCarPlay.ACTION_OFF);
        }
        dir.delete();
        if (!CarPlaySettingsUi.isKeyHoldStock()) throw new AssertionError("hold for the car function");
        System.out.println("TT console keys PASS");
    }
}
