import net.minecraft.SharedConstants;
import net.minecraft.server.Bootstrap;
import net.minecraft.core.BlockPos;
import net.minecraft.core.registries.BuiltInRegistries;
import net.minecraft.world.level.EmptyBlockGetter;
import net.minecraft.world.level.block.Block;
import net.minecraft.world.level.block.state.BlockState;
import net.minecraft.world.phys.AABB;
import net.minecraft.world.phys.Vec3;
import net.minecraft.world.phys.shapes.VoxelShape;

import java.io.*;
import java.nio.charset.StandardCharsets;
import java.util.*;

public class DumpShapes {
    private static String jsonEscape(String s) {
        StringBuilder sb = new StringBuilder(s.length() + 4);
        sb.append('"');
        for (int i = 0; i < s.length(); i++) {
            char c = s.charAt(i);
            if (c == '"' || c == '\\') {
                sb.append('\\').append(c);
            } else {
                sb.append(c);
            }
        }
        sb.append('"');
        return sb.toString();
    }

    public static void main(String[] args) throws Exception {
        if (args.length < 1) {
            System.err.println("Usage: DumpShapes <out_json_path>");
            System.exit(1);
        }
        String outPath = args[0];

        SharedConstants.tryDetectVersion();
        Bootstrap.bootStrap();

        int nStates = Block.BLOCK_STATE_REGISTRY.size();
        int maxBoxesPerState = 0;
        int exceptionCount = 0;
        int floatPrecCount = 0;
        List<String> floatPrecExamples = new ArrayList<>();
        List<String> exceptionsList = new ArrayList<>();

        Map<String, Double> offsetBlocks = new TreeMap<>();
        Set<String> dynamicShapeBlocks = new TreeSet<>();
        Map<String, Float> frictionBlocks = new TreeMap<>();
        Map<String, Float> speedBlocks = new TreeMap<>();
        Map<String, Float> jumpBlocks = new TreeMap<>();

        Set<String> spotCheckNames = new LinkedHashSet<>(Arrays.asList(
            "lantern", "soul_lantern", "copper_lantern", "chest", "oak_fence",
            "cobblestone_wall", "oak_fence_gate", "bamboo", "pointed_dripstone",
            "scaffolding", "barrier", "soul_sand", "honey_block", "snow",
            "anvil", "bell", "brewing_stand", "end_rod", "iron_chain"
        ));
        Map<String, List<String>> spotCheckSamples = new LinkedHashMap<>();
        for (String sn : spotCheckNames) spotCheckSamples.put(sn, new ArrayList<>());

        File outFile = new File(outPath);
        if (outFile.getParentFile() != null) {
            outFile.getParentFile().mkdirs();
        }

        try (BufferedWriter bw = new BufferedWriter(
                new OutputStreamWriter(new FileOutputStream(outFile), StandardCharsets.UTF_8), 1 << 20)) {
            bw.write("{\"n_states\":");
            bw.write(Integer.toString(nStates));
            bw.write(",\"states\":[");

            BlockPos pos0 = BlockPos.ZERO;
            BlockPos pos1 = new BlockPos(1, 0, 1);

            for (int id = 0; id < nStates; id++) {
                if (id > 0) bw.write(',');
                BlockState st = Block.BLOCK_STATE_REGISTRY.byId(id);
                Block blk = st.getBlock();
                String bname = BuiltInRegistries.BLOCK.getKey(blk).getPath();

                if (blk.hasDynamicShape()) dynamicShapeBlocks.add(bname);
                float fr = blk.getFriction();
                if (Math.abs(fr - 0.6f) > 1e-6f) frictionBlocks.put(bname, fr);
                float sf = blk.getSpeedFactor();
                if (Math.abs(sf - 1.0f) > 1e-6f) speedBlocks.put(bname, sf);
                float jf = blk.getJumpFactor();
                if (Math.abs(jf - 1.0f) > 1e-6f) jumpBlocks.put(bname, jf);

                List<AABB> aabbs = Collections.emptyList();
                double offsetXz = 0.0;

                try {
                    VoxelShape coll = st.getCollisionShape(EmptyBlockGetter.INSTANCE, pos0);
                    List<AABB> raw = coll.toAabbs();
                    List<AABB> adjusted = new ArrayList<>(raw.size());

                    if (st.hasOffsetFunction() && !raw.isEmpty()) {
                        List<AABB> aabbs1 = st.getCollisionShape(EmptyBlockGetter.INSTANCE, pos1).toAabbs();
                        if (!raw.equals(aabbs1)) {
                            Vec3 off0 = st.getOffset(pos0);
                            if (Math.abs(off0.y) > 1e-9 || Math.abs(Math.abs(off0.x) - Math.abs(off0.z)) > 1e-9) {
                                System.out.println("WARN odd offset on " + bname + ": " + off0);
                            }
                            for (AABB a : raw) {
                                adjusted.add(new AABB(
                                    a.minX - off0.x, a.minY - off0.y, a.minZ - off0.z,
                                    a.maxX - off0.x, a.maxY - off0.y, a.maxZ - off0.z
                                ));
                            }
                            offsetXz = Math.abs(off0.x);
                            offsetBlocks.put(bname, offsetXz);
                        } else {
                            adjusted.addAll(raw);
                        }
                    } else {
                        adjusted.addAll(raw);
                    }
                    aabbs = adjusted;
                } catch (Throwable t) {
                    exceptionCount++;
                    exceptionsList.add("id=" + id + " " + bname + " -> " + t.getClass().getName() + ": " + t.getMessage());
                }

                if (aabbs.size() > maxBoxesPerState) {
                    maxBoxesPerState = aabbs.size();
                }

                for (AABB a : aabbs) {
                    double[] vals = {a.minX, a.minY, a.minZ, a.maxX, a.maxY, a.maxZ};
                    for (double v : vals) {
                        if (Math.abs((double)(float)v - v) > 1e-12) {
                            floatPrecCount++;
                            if (floatPrecExamples.size() < 20) {
                                floatPrecExamples.add(bname + " state=" + id + " val=" + Double.toString(v) + " float=" + (double)(float)v);
                            }
                        }
                    }
                }

                if (spotCheckNames.contains(bname)) {
                    List<String> samples = spotCheckSamples.get(bname);
                    if (samples.size() < 6) {
                        samples.add(st.toString() + " -> boxes=" + aabbs.size() + " " + aabbs + " offXz=" + offsetXz);
                    }
                }

                bw.write("{\"name\":");
                bw.write(jsonEscape(bname));
                bw.write(",\"boxes\":[");
                for (int i = 0; i < aabbs.size(); i++) {
                    if (i > 0) bw.write(',');
                    AABB a = aabbs.get(i);
                    bw.write('[');
                    bw.write(Double.toString(a.minX)); bw.write(',');
                    bw.write(Double.toString(a.minY)); bw.write(',');
                    bw.write(Double.toString(a.minZ)); bw.write(',');
                    bw.write(Double.toString(a.maxX)); bw.write(',');
                    bw.write(Double.toString(a.maxY)); bw.write(',');
                    bw.write(Double.toString(a.maxZ));
                    bw.write(']');
                }
                bw.write("],\"offset_xz\":");
                bw.write(Double.toString(offsetXz));
                bw.write('}');
            }
            bw.write("]}");
        }

        System.out.println("n_states=" + nStates);
        System.out.println("max_boxes_per_state=" + maxBoxesPerState);
        System.out.println("exception_count=" + exceptionCount);
        for (String e : exceptionsList) System.out.println("EXC: " + e);
        System.out.println("float32_prec_diff_count=" + floatPrecCount);
        for (String ex : floatPrecExamples) System.out.println("F32: " + ex);
        System.out.println("offset_blocks=" + offsetBlocks);
        System.out.println("dynamic_shape_blocks=" + dynamicShapeBlocks);
        System.out.println("friction_blocks=" + frictionBlocks);
        System.out.println("speed_blocks=" + speedBlocks);
        System.out.println("jump_blocks=" + jumpBlocks);
        System.out.println("=== Spot checks ===");
        for (Map.Entry<String, List<String>> e : spotCheckSamples.entrySet()) {
            System.out.println("[" + e.getKey() + "]");
            for (String line : e.getValue()) System.out.println("  " + line);
        }
    }
}
