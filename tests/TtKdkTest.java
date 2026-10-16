import com.luka.carplay.tt.TtKdk;

/** Lifecycle ordering between the route source, display layer and stock tile. */
public final class TtKdkTest {
    private static final StringBuffer events = new StringBuffer();

    private static void check(boolean value, String message) {
        if (!value) throw new AssertionError(message);
    }

    public static void main(String[] args) {
        TtKdk.setGuidanceListener(new TtKdk.GuidanceListener() {
            public void onGuidanceChanged(boolean active) {
                // The stock handler only opens a tile when the display layer exists.
                events.append(active && TtKdk.tileAreaIfActive() != null ? "show;" : "hide;");
            }
        });
        TtKdk.setGuidanceActive(true);
        check(events.toString().equals("hide;"), "guidance before renderer must stay dormant");

        events.setLength(0);
        TtKdk.setTileListener(new TtKdk.GuidanceListener() {
            public void onGuidanceChanged(boolean active) {
                events.append(active ? "place;" : "restore;");
            }
        });
        check(events.toString().equals("place;show;"), "late renderer must place before showing tile");

        events.setLength(0);
        TtKdk.setGuidanceActive(false);
        check(events.toString().equals("restore;hide;"), "route end must restore before hiding");
        TtKdk.setGuidanceActive(false);
        check(events.toString().equals("restore;hide;"), "duplicate state must not notify");

        TtKdk.reportTileArea(10, 20, 30, 40);
        int[] area = TtKdk.tileAreaIfActive();
        check(area[0] == 10 && area[3] == 40, "viewport must follow the tile");
        area[0] = 99;
        check(TtKdk.tileAreaIfActive()[0] == 10, "viewport must be copied");
        TtKdk.setTileListener(null);
        check(TtKdk.tileAreaIfActive() == null, "removed renderer must disable its viewport");
        System.out.println("TT tile lifecycle PASS");
    }
}
