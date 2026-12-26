package dev.betterendfield.next;

import org.json.JSONArray;
import org.json.JSONObject;

import java.io.IOException;
import java.util.LinkedHashMap;
import java.util.Map;
import java.util.HashSet;
import java.util.ArrayList;
import java.util.Set;

/** BEM 1.1 finite option selection; never executes source INI commands. */
final class BemOptions {
    private BemOptions() {}

    // Both fixed appearances and option groups are legal in BEM 2.0.
    // An empty option_groups array is meaningful on a plan-only package.
    static boolean usesOptions(JSONObject entry) {
        return entry.optInt("bem_major",1)>=2 ? entry.has("option_groups")
                : entry.optInt("bem_minor",0)>0;
    }

    static boolean supportsParameters(JSONObject entry) {
        return entry.optInt("bem_major",1)>=2 ? usesOptions(entry) && entry.has("parameters")
                : entry.optInt("bem_minor",0)>=3;
    }

    private static boolean hasResourceTargets(JSONObject entry) {
        return entry.optInt("bem_major",1)>=2 || entry.optInt("bem_minor",0)>=4;
    }

    static LinkedHashMap<String,String> parse(JSONObject entry, String encoded) throws Exception {
        JSONArray groups=entry.getJSONArray("option_groups");
        LinkedHashMap<String,String> values=new LinkedHashMap<>();
        for(int i=0;i<groups.length();++i) {
            JSONObject group=groups.getJSONObject(i);
            String id=group.getString("id"),value=group.getString("default");
            requireToken(id);requireToken(value);
            if(values.put(id,value)!=null) throw new IOException(Text.of("重复的选项组"));
        }
        HashSet<String> seen=new HashSet<>();
        if(!encoded.isEmpty()) for(String pair:encoded.split("&",-1)) {
            String[] parts=pair.split(":",-1);
            if(parts.length!=2 || !values.containsKey(parts[0]) || !seen.add(parts[0])) throw new IOException(Text.of("无效的选项组"));
            values.put(parts[0],parts[1]);
        }
        for(int i=0;i<groups.length();++i) {
            JSONObject group=groups.getJSONObject(i);
            String value=values.get(group.getString("id"));
            requireToken(value);
            JSONArray choices=group.getJSONArray("choices");boolean found=false;
            HashSet<String> choiceIds=new HashSet<>();
            for(int j=0;j<choices.length();++j) {
                String id=choices.getJSONObject(j).getString("id");requireToken(id);
                if(!choiceIds.add(id)) throw new IOException(Text.of("重复的组件选项"));
                found |= value.equals(id);
            }
            if(!found) throw new IOException(Text.of("选项已从包中移除：")+group.getString("name"));
        }
        if(!valid(entry,values)) throw new IOException(Text.of("此选项组合在包内不可达"));
        return values;
    }

    static void requireToken(String value) throws IOException {
        if(value==null || !value.matches("[A-Za-z0-9][A-Za-z0-9_.-]{0,95}")) throw new IOException(Text.of("无效的选项标识"));
    }

    static String appearance(JSONObject entry,String value) throws Exception {
        requireToken(value);
        JSONArray choices=entry.getJSONArray("appearances");
        for(int i=0;i<choices.length();++i) if(value.equals(choices.getString(i))) return value;
        throw new IOException(Text.of("无效的外观选项"));
    }

    static String targetKind(JSONObject entry) throws Exception {
        String kind=hasResourceTargets(entry)?entry.getString("target_kind"):entry.optString("target_kind","character");
        if(!kind.equals("character") && !kind.equals("weapon") &&
                !(entry.optInt("bem_major",1)>=2 && Set.of("npc","enemy","effect","scene","object").contains(kind)))
            throw new IOException(Text.of("无效的模型目标类别"));
        return kind;
    }

    static String targetId(JSONObject entry) throws Exception {
        String id=entry.has("target_id")?entry.getString("target_id"):entry.getString("character_id");
        if(hasResourceTargets(entry) && !entry.has("target_id")) throw new IOException(Text.of("模型包缺少目标标识"));
        requireToken(id);return id;
    }

    static String targetKey(JSONObject entry) throws Exception {return targetKind(entry)+":"+targetId(entry);}

    static String targetLabel(String key) {
        int split=key.indexOf(':');String id=split<0?key:key.substring(split+1);
        return switch (split<0?"":key.substring(0,split)) {
            case "weapon" -> Text.of("武器 · ")+id;
            case "npc" -> "NPC · "+id;
            case "enemy" -> Text.of("敌人 · ")+id;
            case "effect" -> Text.of("特效 · ")+id;
            case "scene" -> Text.of("场景 · ")+id;
            case "object" -> Text.of("物件 · ")+id;
            default -> id;
        };
    }

    static Set<String> resourceKeys(JSONObject entry) throws Exception {
        Set<String> keys=new HashSet<>();
        if(!entry.has("resource_keys")) {
            if(hasResourceTargets(entry)) throw new IOException(Text.of("模型包缺少资源目标"));
            return keys; // Old installed indexes are normalized conservatively by owner.
        }
        JSONArray resources=entry.getJSONArray("resource_keys");
        if(resources.length()<1 || resources.length()>64) throw new IOException(Text.of("无效的模型资源目标"));
        for(int i=0;i<resources.length();++i) {
            String key=resources.getString(i);int split=key.indexOf(':');
            if(split<1) throw new IOException(Text.of("无效的模型资源目标"));
            String platform=key.substring(0,split),name=key.substring(split+1);requireToken(name);
            if(hasResourceTargets(entry) && !name.equals(name.toLowerCase(java.util.Locale.ROOT)))
                throw new IOException(Text.of("无效的模型资源目标"));
            if((!platform.equals("windows-x64") && !platform.equals("android-arm64")) || !keys.add(key))
                throw new IOException(Text.of("无效的模型资源目标"));
        }
        return keys;
    }

    static boolean canStack(JSONObject entry) {
        return entry.optInt("bem_major",1)>=2 && "character".equals(entry.optString("target_kind","character")) &&
                entry.optBoolean("can_stack") && !entry.optBoolean("prefab_bundle");
    }

    static boolean attachment(JSONObject entry) {
        return canStack(entry) && entry.optBoolean("prefab_extension");
    }

    static java.util.Comparator<JSONObject> stackOrder() {
        java.text.Collator names=java.text.Collator.getInstance();
        return java.util.Comparator.comparing((JSONObject p)->p.optString("name"),names)
                .thenComparing(p->p.optString("package_id"));
    }

    static String stackOrder(JSONArray entries) throws Exception {
        ArrayList<JSONObject> models=new ArrayList<>();
        for(int i=0;i<entries.length();++i) if(canStack(entries.getJSONObject(i))) models.add(entries.getJSONObject(i));
        models.sort(stackOrder());
        java.util.LinkedHashSet<String> ids=new java.util.LinkedHashSet<>();
        for(JSONObject entry:models) {
            String id=entry.optString("package_id");
            if(!id.isEmpty() && id.indexOf(',')<0 && id.indexOf(';')<0 && id.indexOf('\n')<0 && id.indexOf('\r')<0) ids.add(id);
        }
        return String.join(",",ids);
    }

    // Ordering is shared by the model shelf, hot switch snapshot and registry.
    // Pausing a layer must leave its enabled flag and saved options untouched.
    static Set<String> pausedExtensions(JSONArray entries) throws Exception {
        java.util.Comparator<JSONObject> order=java.util.Comparator
                .comparing((JSONObject p)->p.optBoolean("events_only")).thenComparing(stackOrder());
        HashSet<String> paused=new HashSet<>();
        Map<String,JSONObject> primary=new LinkedHashMap<>();
        for(int i=0;i<entries.length();++i) {
            JSONObject entry=entries.getJSONObject(i);
            if(!canStack(entry) || !entry.optBoolean("enabled",true)) continue;
            String target=targetKey(entry);
            JSONObject first=primary.get(target);
            if(first==null) {primary.put(target,entry);continue;}
            if(attachment(first) && (!attachment(entry) || order.compare(entry,first)<0)) {
                paused.add(first.getString("generation"));
                primary.put(target,entry);
            } else if(attachment(entry)) paused.add(entry.getString("generation"));
        }
        return paused;
    }

    static boolean conflicts(JSONObject first,JSONObject second) throws Exception {
        if(first.has("package_id") && second.has("package_id") && first.getString("package_id").equals(second.getString("package_id"))) return true;
        if(canStack(first) && canStack(second) && targetKey(first).equals(targetKey(second)))
            return !attachment(first) && !attachment(second);
        if(!hasResourceTargets(first) && !hasResourceTargets(second) && targetKey(first).equals(targetKey(second))) return true;
        Set<String> a=resourceKeys(first),b=resourceKeys(second);
        if(a.isEmpty() || b.isEmpty()) return targetKey(first).equals(targetKey(second));
        Set<String> androidA=androidResourceNames(a);
        Set<String> androidB=androidResourceNames(b);
        for(String name:androidA) if(androidB.contains(name)) return true;
        if(targetKind(first).equals("weapon") && targetKind(second).equals("weapon")) {
            for(String ka:a) for(String kb:b) {
                int sa=ka.indexOf(':'), sb=kb.indexOf(':');
                if(sa>=0 && sb>=0 && ka.substring(sa+1).equals(kb.substring(sb+1))) return true;
            }
        }
        return false;
    }

    static boolean supportsAndroid(JSONObject entry) throws Exception {
        if(!hasResourceTargets(entry)) return true;
        return !androidResourceNames(resourceKeys(entry)).isEmpty();
    }

    private static Set<String> androidResourceNames(Set<String> keys) {
        Set<String> names=new HashSet<>();
        String androidPrefix="android-arm64:",windowsPrefix="windows-x64:";
        for(String key:keys) if(key.startsWith(androidPrefix)) names.add(key.substring(androidPrefix.length()));
        // The native registry falls back to Windows resources when no Android resources are declared.
        if(names.isEmpty()) {
            for(String key:keys) if(key.startsWith(windowsPrefix) && !key.endsWith(":android_unavailable"))
                names.add(key.substring(windowsPrefix.length()));
        }
        return names;
    }

    static void requireAndroid(JSONObject entry) throws Exception {
        if(!supportsAndroid(entry)) throw new IOException(Text.of("此模型包没有 Android 资源目标，无法在当前平台导入或启用"));
    }

    /** Newest enabled entry wins for legacy/corrupt snapshots; keep every package. */
    static JSONArray exclusive(JSONArray entries) throws Exception {
        JSONArray result=new JSONArray(entries.toString());
        HashSet<String> generations=new HashSet<>();
        ArrayList<JSONObject> active=new ArrayList<>();
        for(int i=result.length()-1;i>=0;--i) {
            JSONObject entry=result.getJSONObject(i);
            if(!generations.add(entry.getString("generation"))) throw new IOException(Text.of("重复的模型包版本"));
            targetKey(entry);resourceKeys(entry);
            if(entry.has("enabled") && !(entry.get("enabled") instanceof Boolean)) throw new IOException(Text.of("无效的启用状态"));
            boolean enabled=entry.optBoolean("enabled",true) && supportsAndroid(entry);
            if(enabled) for(JSONObject other:active) if(conflicts(entry,other)) {enabled=false;break;}
            entry.put("enabled",enabled);
            if(enabled) active.add(entry);
        }
        return result;
    }

    static String encode(Map<String,String> values) {
        StringBuilder text=new StringBuilder();
        for(Map.Entry<String,String> item:values.entrySet()) {
            if(text.length()>0) text.append('&');
            text.append(item.getKey()).append(':').append(item.getValue());
        }
        return text.toString();
    }

    static LinkedHashMap<String,String> effective(JSONObject entry, Map<String,String> saved) throws Exception {
        LinkedHashMap<String,String> active=new LinkedHashMap<>();
        JSONArray groups=entry.getJSONArray("option_groups");
        for(int i=0;i<groups.length();++i) {
            JSONObject group=groups.getJSONObject(i);
            if(test(group.opt("available_when"),active))
                active.put(group.getString("id"),saved.get(group.getString("id")));
        }
        return active;
    }

    static boolean valid(JSONObject entry, Map<String,String> saved) throws Exception {
        Map<String,String> active=effective(entry,saved);
        JSONArray constraints=entry.optJSONArray("selection_constraints");
        if(constraints==null) return true;
        for(int i=0;i<constraints.length();++i) if(!test(constraints.get(i),active)) return false;
        return true;
    }

    static boolean test(Object condition, Map<String,String> active) throws Exception {
        if(condition==null || condition==JSONObject.NULL) return true;
        if(condition instanceof Boolean) return (Boolean)condition;
        JSONObject rule=(JSONObject)condition;
        if(rule.has("eq")) {
            JSONArray pair=rule.getJSONArray("eq");
            return pair.getString(1).equals(active.get(pair.getString(0)));
        }
        if(rule.has("all")) {
            JSONArray children=rule.getJSONArray("all");
            for(int i=0;i<children.length();++i) if(!test(children.get(i),active)) return false;
            return true;
        }
        if(rule.has("any")) {
            JSONArray children=rule.getJSONArray("any");
            for(int i=0;i<children.length();++i) if(test(children.get(i),active)) return true;
            return false;
        }
        if(rule.has("not")) return !test(rule.get("not"),active);
        throw new IOException(Text.of("未知选项条件"));
    }
}
