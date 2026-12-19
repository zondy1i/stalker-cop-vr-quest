"""Run production Quest launcher code against a temporary game folder on a JDK."""
from pathlib import Path
import hashlib
import subprocess
import tempfile
import xml.etree.ElementTree as ET
import zipfile


HARNESS = r"""
package org.openxray;
import java.io.*;
import java.util.*;
import java.nio.file.*;
import java.nio.charset.StandardCharsets;

class ModeTest {
    static void file(Path root, String path) throws IOException {
        Path out = root.resolve(path);
        Files.createDirectories(out.getParent());
        Files.write(out, new byte[]{1});
    }

    public static void main(String[] args) throws Exception {
        boolean[] states = {false,true};
        for (boolean quest2 : states) {
            QuestProfile p = new QuestProfile(quest2);
            assert p.defaultWarp()==quest2;
            assert p.refreshKey().equals(quest2 ? "vr_refresh_hz" : "native_vr_refresh_hz");
            assert p.warpKey().equals(quest2 ? "app_warp" : "native_app_warp");
            int[] sizes = quest2 ? new int[]{1024,1152,1280} : new int[]{1184,1376,1536};
            for (int preset=0; preset<3; ++preset) {
                int eye = sizes[preset];
                assert p.eyeSize(preset)==eye;
                assert "off".equals(p.cvars(preset).get("r2_soft_water"));
                assert "off".equals(p.cvars(preset).get("copvr_show_interaction_zones"));
                for (boolean ru : states) for (boolean warp : states)
                for (boolean smooth : states) for (int hz : new int[]{72,90}) {
                    String a = p.arguments(preset, hz, smooth, warp, ru);
                    assert a.contains("-copvr_eye "+eye+"x"+eye+" -copvr_hz "+hz);
                    assert a.contains("-copvr_smooth_turn")==smooth;
                    assert a.contains("-copvr_appsw")==warp;
                    assert a.contains("-copvr_warm_hud")!=quest2;
                    assert a.contains("-copvr_particle_pool")!=quest2;
                    assert a.contains("-copvr_voice_lookup")!=quest2;
                    assert a.contains("-copvr_grass_pairs")==(!quest2 && !warp);
                    assert a.contains("-copvr_native_light")==(!quest2 && !warp && preset==1);
                    assert a.contains("-copvr_world_leaves")==(!quest2 && !warp && preset==1);
                    assert a.contains("-copvr_leaf_cones")==(!quest2 && !warp && preset==1);
                    assert a.contains("-copvr_tile_post")==(!quest2 && !warp && preset==1);
                    assert a.contains("-copvr_cloud_pairs")==(!quest2 && !warp && preset==1);
                    assert a.contains("-copvr_terrain_pairs")==(!quest2 && !warp && preset==1);
                    assert a.contains("-copvr_queue_resources")==(!quest2 && !warp && preset==1 && hz==72);
                    assert a.contains("-copvr_terrain_occlusion")==(!quest2 && !warp && preset==1 && hz==72);
                    assert a.contains("-copvr_lang_rus")==ru;
                    assert a.contains("-copvr_lang_eng")!=ru;
                    assert a.contains("-copvr_quest2")==quest2;
                    assert a.contains("-copvr_light_resolve")==(!quest2 && preset==1);
                    assert !a.contains("-copvr_vrs");
                    assert !a.contains("benchmark") && !a.contains("-copvr_profile");
                    for (String flag : Arrays.asList("stable_aa","fused_aa","masks","relief","contacts","fullbody",
                         "dual_frame","ahead","stereo_views","joint_static_tree","gc_prefetch","thread_submit","oled_regions",
                         "warm_gear","gc_compact","preload_avatar","tree_upload","grass_rows","leaf_reuse","gc_remark","pace_stats"))
                        assert a.contains("-copvr_"+flag);
                }
            }
        }
        assert QuestProfile.preset(3)==1 && QuestProfile.preset(-1)==1 && QuestProfile.refresh(120)==72;
        Path root=Paths.get(".").toRealPath();
        Path game=root.resolve("Download/Call of Pripyat");
        File dir=game.toFile();
        assert GameFolder.missing(dir)!=null;
        for(String name : new String[]{"FSGAME.LTX","resources/configs.db","resources/resources.db0",
            "resources/resources.db1","resources/resources.db2","resources/resources.db3","resources/resources.db4",
            "levels/levels.db0","levels/levels.db1","localization/base_sounds.db","localization/xrussian.db"})
            file(game,name);
        assert "patches/xpatch_02.db".equals(GameFolder.missing(dir));
        file(game,"patches/xpatch_02.db");
        assert GameFolder.missing(dir)==null;
        assert GameFolder.discover(root.toFile()).equals(Collections.singletonList(dir));
        assert GameFolder.underStorage(root.toFile(),"/sdcard/Download/Call of Pripyat").equals(dir);
        try { GameFolder.underStorage(root.toFile(),"../other"); throw new AssertionError(); }
        catch (IOException expected) {}
        String rig="gamedata/configs/copvr_rig.ltx";
        file(game,rig);
        file(game,"_userdara/savedgames/profile.sav");
        file(game,"_userdara/user.ltx");
        Path user=game.resolve("_userdara/user.ltx");
        Files.write(user,new byte[]{(byte)0xcf,(byte)0xf0,10});
        VrFiles.Source assets=name -> Files.newInputStream(Paths.get(args[0],name));
        VrFiles.install(dir,assets,percent->{});
        assert Files.size(game.resolve(rig))>1;
        String version=Files.readString(game.resolve(".copvr-installed")).split(" ")[0];
        assert Files.size(game.resolve(".copvr-backups/"+version+"/configs/copvr_rig.ltx"))==1;
        VrFiles.install(dir,assets,percent->{throw new AssertionError("Reinstalled");});
        assert Arrays.equals(Files.readAllBytes(user),new byte[]{(byte)0xcf,(byte)0xf0,10});
        // Older Quest 3/3S Quality profiles saved soft water as enabled.
        Files.writeString(user,"r2_soft_water on\n", StandardOpenOption.APPEND);
        GameFolder.apply(dir,new QuestProfile(false).cvars(QuestProfile.PRESET_ULTRA));
        List<String> settings = Files.readAllLines(user,StandardCharsets.ISO_8859_1);
        assert settings.contains("r2_soft_water off");
        assert settings.stream().filter(line -> line.startsWith("r2_soft_water ")).count()==1;
        GameFolder.apply(dir,new QuestProfile(false).cvars(1));
        assert Files.readAllBytes(user)[0]==(byte)0xcf;
        assert Files.size(game.resolve("_userdara/savedgames/profile.sav"))==1;
        assert Files.readString(user,StandardCharsets.ISO_8859_1).contains("renderer renderer_rgl");
        Files.delete(game.resolve(rig));
        VrFiles.install(dir,assets,percent->{});
        assert Files.size(game.resolve(rig))>1;
    }
}
"""


def main():
    app = Path(__file__).resolve().parents[1] / "android/app/src/main"
    assets = app / "assets"
    digest, count, size = (assets / "copvr.id").read_text().split()
    archive = assets / "copvr.zip"
    assert digest == hashlib.sha256(archive.read_bytes()).hexdigest()
    with zipfile.ZipFile(archive) as z:
        assert len(z.infolist()) == int(count)
        assert sum(entry.file_size for entry in z.infolist()) == int(size)
        assert all(name.startswith("gamedata/") and ".." not in name and
                   not name.endswith((".db", ".sav", ".ozz", ".skyv")) for name in z.namelist())
    def translations(folder):
        return {s.get("name") for s in ET.parse(app/"res"/folder/"strings.xml").getroot() if s.text}
    assert translations("values") == translations("values-ru")
    with tempfile.TemporaryDirectory() as work:
        java = Path(work) / "ModeTest.java"
        java.write_text(HARNESS, encoding="utf-8")
        files = [str(app/"java/org/openxray"/(name+".java")) for name in ("GameFolder", "VrFiles", "QuestProfile")]
        subprocess.run(["javac", "-encoding", "UTF-8", "-d", ".", *files, java.name], cwd=work, check=True)
        subprocess.run(["java", "-ea", "-cp", ".", "org.openxray.ModeTest", str(assets)], cwd=work, check=True)
    print("PASS Quest presets, comfort, languages, discovery, VR install, repair and saves")


if __name__ == "__main__":
    main()
