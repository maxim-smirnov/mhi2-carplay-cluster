import java.nio.file.*;
import java.util.jar.JarFile;
import org.objectweb.asm.*;
import org.objectweb.asm.tree.*;

/** TT only: puts TtWireless between the HMI and the Smartphone Integrator. The stock controller
 *  keeps its body; its listener and its service pass through TtWireless as they are stored. */
public final class SmartphoneDsiPatch {
    private static final String CLASS =
        "de/audi/app/terminalmode/dsi/smartphoneintegration/SmartphoneIntegrationDSILifecycleController";
    private static final String DSI = "org/dsi/ifc/smartphoneintegration/DSISmartphoneIntegration";
    private static final String WIRELESS = "com/luka/carplay/tt/TtWireless";

    public static void main(String[] args) throws Exception {
        byte[] input;
        try (JarFile jar = new JarFile(args[0])) {
            input = TransportDevicePatch.read(jar, CLASS);
        }
        String hash = TransportDevicePatch.sha(input);
        TransportDevicePatch.require(
            hash.equals("3bbac12ea275cf95817fa54c602b9a85dd8f564f7b9a0735077096318f41234c"), // TT MU1339
            "Unrecognized SmartphoneIntegrationDSILifecycleController sha256=" + hash);
        ClassNode c = new ClassNode();
        new ClassReader(input).accept(c, 0);
        c.version = Opcodes.V1_4;
        int listeners = 0, services = 0;
        for (MethodNode m : c.methods) {
            for (AbstractInsnNode insn = m.instructions.getFirst(); insn != null; insn = insn.getNext()) {
                if (insn.getOpcode() != Opcodes.PUTFIELD) continue;
                String field = ((FieldInsnNode) insn).name;
                if (m.name.equals("<init>") && field.equals("dsiListener")) {
                    m.instructions.insertBefore(insn, wrap("listener", "L" + DSI + "Listener;"));
                    listeners++;
                } else if (m.name.equals("addDSIService") && field.equals("dsiSmartphoneIntegration")
                        && insn.getPrevious().getOpcode() == Opcodes.CHECKCAST) {
                    m.instructions.insertBefore(insn, wrap("service", "L" + DSI + ";"));
                    services++;
                }
            }
        }
        TransportDevicePatch.require(listeners == 1 && services == 1,
            "Expected one listener and one service, got " + listeners + " and " + services);
        ClassWriter out = new ClassWriter(0);
        c.accept(out);
        Path path = Paths.get(args[1], CLASS + ".class");
        Files.createDirectories(path.getParent());
        Files.write(path, out.toByteArray());
    }

    private static MethodInsnNode wrap(String method, String type) {
        return new MethodInsnNode(Opcodes.INVOKESTATIC, WIRELESS, method, "(" + type + ")" + type, false);
    }
}
