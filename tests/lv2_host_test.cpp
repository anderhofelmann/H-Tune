// Mini-host LV2 para testar o plugin compilado, como o Ardour faria.
// Uso: lv2_host_test entrada.wav saida.wav [simbolo=valor ...]
// Compilar: g++ -O2 lv2_host_test.cpp $(pkg-config --cflags --libs lilv-0) -o lv2_host_test
#include <lilv/lilv.h>
#include <lv2/atom/atom.h>
#include <lv2/urid/urid.h>
#include <lv2/options/options.h>
#include <lv2/buf-size/buf-size.h>
#include <lv2/parameters/parameters.h>
#include <lv2/worker/worker.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

static std::map<std::string, LV2_URID> uris;
static LV2_URID mapUri(LV2_URID_Map_Handle, const char* uri)
{
    auto it = uris.find(uri);
    if (it != uris.end()) return it->second;
    const LV2_URID id = LV2_URID(uris.size() + 1);
    uris[uri] = id;
    return id;
}
static const char* unmapUri(LV2_URID_Unmap_Handle, LV2_URID urid)
{
    for (auto& kv : uris) if (kv.second == urid) return kv.first.c_str();
    return nullptr;
}

// trabalhador síncrono (o Ardour faz isso numa thread separada)
static LilvInstance* gInst = nullptr;
static LV2_Worker_Status respond(LV2_Worker_Respond_Handle, uint32_t size, const void* data)
{
    auto* iface = static_cast<const LV2_Worker_Interface*>(lilv_instance_get_extension_data(gInst, LV2_WORKER__interface));
    if (iface && iface->work_response) iface->work_response(lilv_instance_get_handle(gInst), size, data);
    return LV2_WORKER_SUCCESS;
}
static LV2_Worker_Status scheduleWork(LV2_Worker_Schedule_Handle, uint32_t size, const void* data)
{
    auto* iface = static_cast<const LV2_Worker_Interface*>(lilv_instance_get_extension_data(gInst, LV2_WORKER__interface));
    if (iface && iface->work) iface->work(lilv_instance_get_handle(gInst), respond, nullptr, size, data);
    return LV2_WORKER_SUCCESS;
}

struct Wav { std::vector<float> x; uint32_t sr = 48000; };

static Wav readWav(const char* path)
{
    Wav w;
    FILE* f = std::fopen(path, "rb");
    if (!f) { std::perror(path); std::exit(1); }
    char hdr[44];
    if (std::fread(hdr, 1, 44, f) != 44) std::exit(1);
    std::memcpy(&w.sr, hdr + 24, 4);
    int16_t s;
    while (std::fread(&s, 2, 1, f) == 1) w.x.push_back(s / 32768.f);
    std::fclose(f);
    return w;
}

static void writeWav(const char* path, const std::vector<float>& x, uint32_t sr)
{
    FILE* f = std::fopen(path, "wb");
    const uint32_t n = uint32_t(x.size()), bytes = n * 2, br = sr * 2, riff = 36 + bytes, fl = 16;
    const uint16_t fmt = 1, ch = 1, ba = 2, bits = 16;
    std::fwrite("RIFF", 1, 4, f); std::fwrite(&riff, 4, 1, f); std::fwrite("WAVEfmt ", 1, 8, f); std::fwrite(&fl, 4, 1, f);
    std::fwrite(&fmt, 2, 1, f); std::fwrite(&ch, 2, 1, f); std::fwrite(&sr, 4, 1, f); std::fwrite(&br, 4, 1, f);
    std::fwrite(&ba, 2, 1, f); std::fwrite(&bits, 2, 1, f); std::fwrite("data", 1, 4, f); std::fwrite(&bytes, 4, 1, f);
    for (float v : x) { const int16_t s = int16_t((v > 1 ? 1 : v < -1 ? -1 : v) * 32000); std::fwrite(&s, 2, 1, f); }
    std::fclose(f);
}

int main(int argc, char** argv)
{
    if (argc < 3) { std::fprintf(stderr, "uso: %s entrada.wav saida.wav [simbolo=valor...]\n", argv[0]); return 1; }
    const Wav in = readWav(argv[1]);

    LilvWorld* world = lilv_world_new();
    lilv_world_load_all(world);
    LilvNode* uri = lilv_new_uri(world, "https://github.com/anderhofelmann/h-tune");
    const LilvPlugin* plug = lilv_plugins_get_by_uri(lilv_world_get_all_plugins(world), uri);
    if (!plug) { std::fprintf(stderr, "plugin não encontrado (LV2_PATH?)\n"); return 1; }

    LV2_URID_Map map = {nullptr, mapUri};
    LV2_URID_Unmap unmap = {nullptr, unmapUri};
    LV2_Feature fMap = {LV2_URID__map, &map}, fUnmap = {LV2_URID__unmap, &unmap};
    static int32_t blockLen = 256;
    static float srate = 0;
    srate = float(in.sr);
    const LV2_URID tInt = mapUri(nullptr, LV2_ATOM__Int), tFloat = mapUri(nullptr, LV2_ATOM__Float);
    LV2_Options_Option opts[] = {
        {LV2_OPTIONS_INSTANCE, 0, mapUri(nullptr, LV2_BUF_SIZE__maxBlockLength), sizeof(int32_t), tInt, &blockLen},
        {LV2_OPTIONS_INSTANCE, 0, mapUri(nullptr, LV2_BUF_SIZE__nominalBlockLength), sizeof(int32_t), tInt, &blockLen},
        {LV2_OPTIONS_INSTANCE, 0, mapUri(nullptr, LV2_PARAMETERS__sampleRate), sizeof(float), tFloat, &srate},
        {LV2_OPTIONS_INSTANCE, 0, 0, 0, 0, nullptr}};
    LV2_Feature fOpts = {LV2_OPTIONS__options, opts}, fBounded = {LV2_BUF_SIZE__boundedBlockLength, nullptr};
    LV2_Worker_Schedule sched = {nullptr, scheduleWork};
    LV2_Feature fWorker = {LV2_WORKER__schedule, &sched};
    const LV2_Feature* features[] = {&fMap, &fUnmap, &fOpts, &fBounded, &fWorker, nullptr};

    LilvInstance* inst = lilv_plugin_instantiate(plug, in.sr, features);
    if (!inst) { std::fprintf(stderr, "falha ao instanciar\n"); return 1; }
    gInst = inst;

    LilvNode* audio = lilv_new_uri(world, LILV_URI_AUDIO_PORT);
    LilvNode* control = lilv_new_uri(world, LILV_URI_CONTROL_PORT);
    LilvNode* input = lilv_new_uri(world, LILV_URI_INPUT_PORT);
    LilvNode* atom = lilv_new_uri(world, LV2_ATOM__AtomPort);

    const uint32_t nports = lilv_plugin_get_num_ports(plug), block = 256;
    std::vector<float> ctrl(nports, 0.f), inBuf(block), outBuf(block);
    std::vector<std::vector<uint8_t>> atomBufs(nports);
    int latencyPort = -1;
    std::map<std::string, float> overrides;
    for (int i = 3; i < argc; ++i) { const char* eq = std::strchr(argv[i], '='); if (eq) overrides[std::string(argv[i], size_t(eq - argv[i]))] = std::atof(eq + 1); }

    for (uint32_t p = 0; p < nports; ++p) {
        const LilvPort* port = lilv_plugin_get_port_by_index(plug, p);
        const std::string sym = lilv_node_as_string(lilv_port_get_symbol(plug, port));
        if (lilv_port_is_a(plug, port, audio)) {
            lilv_instance_connect_port(inst, p, lilv_port_is_a(plug, port, input) ? inBuf.data() : outBuf.data());
        } else if (lilv_port_is_a(plug, port, control)) {
            LilvNode* def = nullptr;
            lilv_port_get_range(plug, port, &def, nullptr, nullptr);
            ctrl[p] = def ? lilv_node_as_float(def) : 0.f;
            if (overrides.count(sym)) ctrl[p] = overrides[sym];
            if (sym == "lv2_latency") latencyPort = int(p);
            lilv_instance_connect_port(inst, p, &ctrl[p]);
        } else if (lilv_port_is_a(plug, port, atom)) {
            atomBufs[p].assign(8192, 0);
            auto* seq = reinterpret_cast<LV2_Atom_Sequence*>(atomBufs[p].data());
            seq->atom.type = mapUri(nullptr, LV2_ATOM__Sequence);
            seq->atom.size = lilv_port_is_a(plug, port, input) ? sizeof(LV2_Atom_Sequence_Body) : 8192 - sizeof(LV2_Atom);
            lilv_instance_connect_port(inst, p, seq);
        } else {
            lilv_instance_connect_port(inst, p, nullptr);
        }
    }

    lilv_instance_activate(inst);
    std::vector<float> out;
    for (size_t i = 0; i < in.x.size() + 4800; i += block) {
        for (uint32_t k = 0; k < block; ++k) inBuf[k] = i + k < in.x.size() ? in.x[i + k] : 0.f;
        for (uint32_t p = 0; p < nports; ++p)
            if (!atomBufs[p].empty()) {
                auto* seq = reinterpret_cast<LV2_Atom_Sequence*>(atomBufs[p].data());
                const LilvPort* port = lilv_plugin_get_port_by_index(plug, p);
                seq->atom.size = lilv_port_is_a(plug, port, input) ? sizeof(LV2_Atom_Sequence_Body) : 8192 - sizeof(LV2_Atom);
            }
        lilv_instance_run(inst, block);
        out.insert(out.end(), outBuf.begin(), outBuf.end());
    }
    const int lat = latencyPort >= 0 ? int(ctrl[size_t(latencyPort)]) : 0;
    std::printf("atraso informado pelo plugin: %d amostras (%.1f ms)\n", lat, lat * 1000.0 / in.sr);
    out.erase(out.begin(), out.begin() + lat);
    out.resize(in.x.size());
    writeWav(argv[2], out, in.sr);
    lilv_instance_deactivate(inst);
    lilv_instance_free(inst);
    lilv_world_free(world);
    return 0;
}
