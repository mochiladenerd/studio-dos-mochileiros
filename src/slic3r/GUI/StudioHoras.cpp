#include "StudioHoras.hpp"

#include <chrono>
#include <cstdio>
#include <map>
#include <set>
#include <mutex>
#include <thread>

#include <boost/filesystem.hpp>
#include <boost/log/trivial.hpp>
#include <boost/nowide/fstream.hpp>
#include <nlohmann/json.hpp>

#include "GUI_App.hpp"
#include "StudioMochilaPanel.hpp"
#include "libslic3r/Utils.hpp"
#include "slic3r/Utils/NetworkAgent.hpp"
#include "slic3r/Utils/CloudProvider.hpp"

namespace Slic3r { namespace GUI { namespace StudioHoras {

using json = nlohmann::json;
namespace fs = boost::filesystem;

namespace {

struct Conta {
    double    segundos   = 0;
    int       impressoes = 0;
    long long quando     = 0;   // epoch da última conta (0 = nunca)
    bool      sabe       = false;
    bool      pedindo    = false;
    std::string fonte;
};

std::mutex& trava()
{
    static std::mutex m;
    return m;
}

std::map<std::string, Conta>& contas()
{
    static std::map<std::string, Conta> c;
    return c;
}

long long agora()
{
    return (long long) std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

std::string arquivo()
{
    return (fs::path(data_dir()) / "studio_horas.json").string();
}

// Lê o arquivo uma vez (chamada com a trava pega).
void carregar()
{
    static bool carregou = false;
    if (carregou) return;
    carregou = true;
    try {
        boost::nowide::ifstream f(arquivo());
        if (!f) return;
        json j = json::parse(f, nullptr, false);
        if (!j.is_object()) return;
        for (auto it = j.begin(); it != j.end(); ++it) {
            if (!it.value().is_object()) continue;
            Conta c;
            c.segundos   = it.value().value("segundos", 0.0);
            c.impressoes = it.value().value("impressoes", 0);
            c.quando     = it.value().value("quando", 0LL);
            c.fonte      = it.value().value("fonte", std::string());
            c.sabe       = c.quando > 0;
            contas()[it.key()] = c;
        }
    } catch (...) {}
}

// Grava (chamada com a trava pega).
void gravar()
{
    json j = json::object();
    for (const auto& p : contas())
        if (p.second.sabe)
            j[p.first] = {{"segundos", p.second.segundos}, {"impressoes", p.second.impressoes}, {"quando", p.second.quando},
                          {"fonte", p.second.fonte}};
    try {
        boost::nowide::ofstream f(arquivo());
        f << j.dump(1);
    } catch (...) {}
}

// Dias desde 1970-01-01 (algoritmo de Howard Hinnant), para não depender de timegm/_mkgmtime.
long long dias_desde_1970(int a, int m, int d)
{
    a -= m <= 2;
    const long long era = (a >= 0 ? a : a - 399) / 400;
    const unsigned  yoe = (unsigned) (a - era * 400);
    const unsigned  doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const unsigned  doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + (long long) doe - 719468;
}

// "2026-12-18T10:22:05Z" -> segundos (UTC); -1 quando não entende.
long long iso(const std::string& s)
{
    int a = 0, m = 0, d = 0, h = 0, mi = 0, se = 0;
    if (std::sscanf(s.c_str(), "%d-%d-%dT%d:%d:%d", &a, &m, &d, &h, &mi, &se) < 6) return -1;
    if (a < 2000 || m < 1 || m > 12 || d < 1 || d > 31) return -1;
    return dias_desde_1970(a, m, d) * 86400 + h * 3600 + mi * 60 + se;
}

double numero(const json& j, const char* k)
{
    if (!j.contains(k)) return 0;
    if (j[k].is_number()) return j[k].get<double>();
    if (j[k].is_string()) {
        try { return std::stod(j[k].get<std::string>()); } catch (...) {}
    }
    return 0;
}

// Quanto uma impressão do histórico durou: o fim menos o começo quando os dois vêm (e fazem sentido), senão o tempo
// previsto do fatiamento.
double duracao(const json& h)
{
    const std::string ini = h.contains("startTime") && h["startTime"].is_string() ? h["startTime"].get<std::string>() : "";
    const std::string fim = h.contains("endTime") && h["endTime"].is_string() ? h["endTime"].get<std::string>() : "";
    const long long a = iso(ini), b = iso(fim);
    if (a > 0 && b > a && b - a < 7LL * 86400) return double(b - a);
    return numero(h, "costTime");
}

void contar_bambu(const std::string& dev_id)
{
    double soma = 0;
    int    quantas = 0;
    bool   ok = false;
    NetworkAgent* agente = wxGetApp().getAgent();
    if (agente && agente->is_user_login(BBL_CLOUD_PROVIDER)) {
        int offset = 0;
        for (int pagina = 0; pagina < 80; ++pagina) {
            TaskQueryParams p;
            p.dev_id = dev_id;
            p.offset = offset;
            p.limit  = 100;
            std::string corpo;
            const int r = agente->get_user_tasks(p, &corpo, BBL_CLOUD_PROVIDER);
            if (r != 0) break;
            json j = json::parse(corpo, nullptr, false);
            if (j.is_discarded()) break;
            if (j.contains("data") && j["data"].is_object()) j = j["data"];
            if (!j.contains("hits") || !j["hits"].is_array()) { ok = true; break; }
            const json& hits = j["hits"];
            ok = true;
            for (const auto& h : hits) {
                if (!h.is_object()) continue;
                // O histórico é da conta: só o que foi nesta impressora
                if (h.contains("deviceId") && h["deviceId"].is_string() && h["deviceId"].get<std::string>() != dev_id) continue;
                soma += duracao(h);
                ++quantas;
            }
            offset += (int) hits.size();
            const int total = (int) numero(j, "total");
            if (hits.empty() || (total > 0 && offset >= total)) break;
        }
    }
    {
        std::lock_guard<std::mutex> l(trava());
        Conta& c  = contas()[dev_id];
        c.pedindo = false;
        c.quando  = agora();
        if (ok) {
            c.segundos   = soma;
            c.impressoes = quantas;
            c.sabe       = true;
            c.fonte      = "histórico da nuvem Bambu";
            gravar();
        }
    }
    if (ok) wxGetApp().CallAfter([]() { StudioMochilaPanel::avisar(); });
}

std::string milhar(long long n)
{
    std::string s = std::to_string(n), r;
    int c = 0;
    for (auto it = s.rbegin(); it != s.rend(); ++it) {
        if (c > 0 && c % 3 == 0) r.insert(r.begin(), '.');
        r.insert(r.begin(), *it);
        ++c;
    }
    return r;
}

} // namespace

std::string texto(const std::string& dev_id)
{
    if (dev_id.empty()) return "";
    std::lock_guard<std::mutex> l(trava());
    carregar();
    auto it = contas().find(dev_id);
    if (it == contas().end() || !it->second.sabe) return "";
    const long long horas = (long long) (it->second.segundos / 3600.0 + 0.5);
    std::string t = milhar(horas) + " h impressas";
    if (it->second.impressoes > 0)
        t += " - " + milhar(it->second.impressoes) + (it->second.impressoes == 1 ? " impressão" : " impressões");
    return t;
}

std::string fonte(const std::string& dev_id)
{
    std::lock_guard<std::mutex> l(trava());
    carregar();
    auto it = contas().find(dev_id);
    return it == contas().end() ? std::string() : it->second.fonte;
}

void pedir(const std::string& dev_id)
{
    if (dev_id.empty()) return;
    {
        std::lock_guard<std::mutex> l(trava());
        carregar();
        Conta& c = contas()[dev_id];
        if (c.pedindo) return;
        if (c.quando > 0 && agora() - c.quando < 6 * 3600) return;
        c.pedindo = true;
    }
    std::thread([dev_id]() {
        try {
            contar_bambu(dev_id);
        } catch (...) {
            std::lock_guard<std::mutex> l(trava());
            contas()[dev_id].pedindo = false;
            contas()[dev_id].quando  = agora();
        }
    }).detach();
}

namespace {

struct Contada { double segundos = 0; int impressoes = 0; };

std::map<std::string, Contada>& contadas_mapa()
{
    static std::map<std::string, Contada> m;
    static bool leu = false;
    if (!leu) {
        leu = true;
        try {
            boost::nowide::ifstream f((fs::path(data_dir()) / "studio_horas_contadas.json").string());
            if (f) {
                json j = json::parse(f, nullptr, false);
                if (j.is_object())
                    for (auto it = j.begin(); it != j.end(); ++it)
                        if (it.value().is_object())
                            m[it.key()] = {it.value().value("segundos", 0.0), it.value().value("impressoes", 0)};
            }
        } catch (...) {}
    }
    return m;
}

void gravar_contadas()
{
    json j = json::object();
    for (const auto& p : contadas_mapa()) j[p.first] = {{"segundos", p.second.segundos}, {"impressoes", p.second.impressoes}};
    try {
        boost::nowide::ofstream f((fs::path(data_dir()) / "studio_horas_contadas.json").string());
        f << j.dump(1);
    } catch (...) {}
}

std::set<std::string>& ocultas_conjunto()
{
    static std::set<std::string> s;
    static bool leu = false;
    if (!leu) {
        leu = true;
        try {
            boost::nowide::ifstream f((fs::path(data_dir()) / "studio_ocultas.json").string());
            if (f) {
                json j = json::parse(f, nullptr, false);
                if (j.is_array())
                    for (const auto& x : j)
                        if (x.is_string()) s.insert(x.get<std::string>());
            }
        } catch (...) {}
    }
    return s;
}

std::map<std::string, long long>& inicios()
{
    static std::map<std::string, long long> m;
    return m;
}

} // namespace

void somar(const std::string& chave, double segundos, int impressoes)
{
    if (chave.empty() || segundos <= 0) return;
    std::lock_guard<std::mutex> l(trava());
    Contada& c = contadas_mapa()[chave];
    c.segundos += segundos;
    c.impressoes += impressoes;
    gravar_contadas();
}

std::string contadas(const std::string& chave)
{
    std::lock_guard<std::mutex> l(trava());
    auto it = contadas_mapa().find(chave);
    if (it == contadas_mapa().end() || it->second.segundos <= 0) return "";
    const long long horas = (long long) (it->second.segundos / 3600.0 + 0.5);
    std::string t = milhar(horas) + " h impressas";
    if (it->second.impressoes > 0)
        t += " - " + milhar(it->second.impressoes) + (it->second.impressoes == 1 ? " impressão" : " impressões");
    return t;
}

void viu(const std::string& chave, bool imprimindo)
{
    if (chave.empty()) return;
    double soma = 0;
    {
        std::lock_guard<std::mutex> l(trava());
        auto it = inicios().find(chave);
        if (imprimindo) {
            if (it == inicios().end()) inicios()[chave] = agora();
            return;
        }
        if (it == inicios().end()) return;
        soma = double(agora() - it->second);
        inicios().erase(it);
    }
    if (soma > 60 && soma < 7 * 86400.0) somar(chave, soma, 1);
}

bool oculta(const std::string& chave)
{
    if (chave.empty()) return false;
    std::lock_guard<std::mutex> l(trava());
    return ocultas_conjunto().count(chave) > 0;
}

void ocultar(const std::string& chave, bool esconder)
{
    if (chave.empty()) return;
    std::lock_guard<std::mutex> l(trava());
    auto& s = ocultas_conjunto();
    if (esconder) s.insert(chave); else s.erase(chave);
    json j = json::array();
    for (const auto& x : s) j.push_back(x);
    try {
        boost::nowide::ofstream f((fs::path(data_dir()) / "studio_ocultas.json").string());
        f << j.dump();
    } catch (...) {}
}

}}} // namespace Slic3r::GUI::StudioHoras
