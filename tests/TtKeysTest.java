import com.luka.carplay.connectivity.CarPlaySettingsUi;
import com.luka.carplay.input.ConsoleKeyCarPlay;
import com.luka.carplay.tt.TtKeys;
import java.io.File;

/* TT console keys: stock without the marker file, shortcuts with it, no "media:" URL (the TT has
 * no hook to fill it in), and the settings class really asks TtKeys. */
public final class TtKeysTest {
    private static void check(int key, int action) {
        if (TtKeys.action(key) != action || CarPlaySettingsUi.keyAction(key) != action)
            throw new AssertionError(ConsoleKeyCarPlay.keyName(key) + ": " + TtKeys.action(key) + "/"
                + CarPlaySettingsUi.keyAction(key) + " instead of " + action);
    }

    public static void main(String[] args) throws Exception {
        File marker = File.createTempFile("tt-keys", null);
        TtKeys.setMarker(marker.getPath());
        for (int round = 0; round < 2; round++) {
            if (!marker.exists() && !marker.createNewFile()) throw new AssertionError("marker");
            check(ConsoleKeyCarPlay.KEY_NAV, ConsoleKeyCarPlay.ACTION_MAPS);
            check(ConsoleKeyCarPlay.KEY_MEDIA, ConsoleKeyCarPlay.ACTION_NOWPLAYING);
            check(ConsoleKeyCarPlay.KEY_TEL, ConsoleKeyCarPlay.ACTION_PHONE);
            check(ConsoleKeyCarPlay.KEY_RADIO, ConsoleKeyCarPlay.ACTION_OFF);
            check(ConsoleKeyCarPlay.KEY_MENU, ConsoleKeyCarPlay.ACTION_OFF);
            check(ConsoleKeyCarPlay.KEY_BACK, ConsoleKeyCarPlay.ACTION_OFF);
            if (!marker.delete()) throw new AssertionError("marker");
            for (int k = -1; k <= ConsoleKeyCarPlay.KEY_COUNT; k++) check(k, ConsoleKeyCarPlay.ACTION_OFF);
        }
        if (!CarPlaySettingsUi.isKeyHoldStock()) throw new AssertionError("hold for the car function");
        System.out.println("TT console keys PASS");
    }
}
