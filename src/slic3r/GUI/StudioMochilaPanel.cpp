#include "StudioTema.hpp"
#include "StudioEscolha.hpp"
#include "StudioMochilaPanel.hpp"
#include "StudioPedidosMN.hpp"
#include "WebUserLoginDialog.hpp"

#include <algorithm>
#include <atomic>
#include <thread>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <functional>
#include <regex>
#include <set>
#include <map>

#include <wx/button.h>
#include <wx/checkbox.h>
#include <wx/choice.h>
#include <wx/clipbrd.h>
#include <wx/dataobj.h>
#include <wx/dialog.h>
#include <wx/filedlg.h>
#include <wx/gauge.h>
#include <wx/image.h>
#include <wx/listbox.h>
#include <wx/choicdlg.h>
#include <wx/radiobox.h>
#include <wx/textctrl.h>
#include <wx/progdlg.h>
#include <wx/notebook.h>
#include <wx/simplebook.h>
#include <wx/listctrl.h>
#include <wx/menu.h>
#include <wx/cursor.h>
#include <wx/dcclient.h>
#include <wx/dcmemory.h>
#include <wx/imaglist.h>
#include <wx/sizer.h>
#include <wx/statbmp.h>
#include <wx/statbox.h>
#include <wx/statline.h>
#include <wx/stattext.h>
#include <wx/timer.h>
#include <wx/utils.h>
#include <wx/weakref.h>

#include <boost/filesystem.hpp>
#include <boost/log/trivial.hpp>
#include <boost/nowide/fstream.hpp>
#include <nlohmann/json.hpp>
#include <miniz.h>

#include "GUI.hpp"
#include "StudioMarcas.hpp"
#include "GUI_App.hpp"
#include "MainFrame.hpp"
#include "MsgDialog.hpp"
#include "Plater.hpp"
#include "PartPlate.hpp"
#include "SelectMachine.hpp"
#include "StudioHoras.hpp"
#include "Jobs/PrintJob.hpp"
#include <wx/busyinfo.h>
#include "Jobs/PlaterWorker.hpp"
#include "Jobs/BoostThreadWorker.hpp"
#include "Jobs/ProgressIndicator.hpp"
#include "GLToolbar.hpp"
#include "DeviceManager.hpp"
#include "DeviceCore/DevManager.h"
#include "DeviceCore/DevConfigUtil.h"
#include "DeviceCore/DevDefs.h"
#include "DeviceCore/DevFilaSystem.h"
#include "DeviceCore/DevBed.h"
#include "DeviceCore/DevExtruderSystem.h"
#include "DeviceCore/DevStorage.h"
#include "libslic3r/AppConfig.hpp"
#include "libslic3r/Utils.hpp"
#include "libslic3r/miniz_extension.hpp"
#include "slic3r/Utils/NetworkAgent.hpp"
#include "slic3r/Utils/CloudProvider.hpp"

namespace Slic3r { namespace GUI {

using json = nlohmann::json;
namespace fs = boost::filesystem;
static void abrir_login_de_outra_conta_bambu();

wxDEFINE_EVENT(EVT_STUDIO_FILA_ENVIADA, wxCommandEvent);

namespace {

const wxColour LARANJA(240, 122, 16);
const wxColour CINZA(120, 120, 120);
const wxColour VERDE(30, 150, 80);
const wxColour AZUL(40, 110, 200);
const wxColour VERMELHO(200, 50, 50);

wxString tx(const std::string& s) { return wxString::FromUTF8(s.c_str()); }

wxWeakRef<StudioMochilaPanel>& aba_aberta()
{
    static wxWeakRef<StudioMochilaPanel> p;
    return p;
}

std::string agora_na_tela()
{
    std::time_t t = std::time(nullptr);
    char buf[32];
    std::strftime(buf, sizeof(buf), "%d/%m/%Y %H:%M", std::localtime(&t));
    return buf;
}

std::string hora_daqui_a(int segundos)
{
    std::time_t t = std::time(nullptr) + segundos;
    char buf[16];
    std::strftime(buf, sizeof(buf), "%H:%M", std::localtime(&t));
    return buf;
}

std::string texto(const json& j, const char* k)
{
    if (!j.contains(k)) return "";
    if (j[k].is_string()) return j[k].get<std::string>();
    if (j[k].is_number_integer()) return std::to_string(j[k].get<long long>());
    return "";
}

std::string atributo(const std::string& tag, const std::string& nome)
{
    const std::string chave = nome + "=\"";
    size_t p = tag.find(" " + chave);
    if (p == std::string::npos) return "";
    p += chave.size() + 1;
    const size_t f = tag.find('"', p);
    return f == std::string::npos ? "" : tag.substr(p, f - p);
}

std::string metadado(const std::string& bloco, const std::string& chave)
{
    const std::string procura = "key=\"" + chave + "\"";
    size_t p = bloco.find(procura);
    if (p == std::string::npos) return "";
    const size_t ini = bloco.rfind('<', p);
    const size_t fim = bloco.find('>', p);
    if (ini == std::string::npos || fim == std::string::npos) return "";
    return atributo(bloco.substr(ini, fim - ini), "value");
}

bool ler_do_zip(mz_zip_archive& z, const std::string& nome, std::string& saida)
{
    const int i = mz_zip_reader_locate_file(&z, nome.c_str(), nullptr, 0);
    if (i < 0) return false;
    size_t tam = 0;
    void* p = mz_zip_reader_extract_to_heap(&z, (mz_uint) i, &tam, 0);
    if (!p) return false;
    saida.assign((const char*) p, tam);
    mz_free(p);
    return true;
}

// "#FF8800", "FF8800FF" -> (r, g, b); false quando não entende
bool cor_rgb(const std::string& c, int& r, int& g, int& b)
{
    std::string s = c;
    if (!s.empty() && s[0] == '#') s = s.substr(1);
    if (s.size() < 6) return false;
    try {
        r = std::stoi(s.substr(0, 2), nullptr, 16);
        g = std::stoi(s.substr(2, 2), nullptr, 16);
        b = std::stoi(s.substr(4, 2), nullptr, 16);
    } catch (...) { return false; }
    return true;
}

wxColour cor_wx(const std::string& c)
{
    int r = 0, g = 0, b = 0;
    return cor_rgb(c, r, g, b) ? wxColour(r, g, b) : wxColour(200, 200, 200);
}

std::string gramas_na_tela(double g)
{
    if (g <= 0) return "";
    char buf[32];
    std::snprintf(buf, sizeof(buf), g >= 100 ? "%.0f g" : "%.1f g", g);
    std::string s = buf;
    std::replace(s.begin(), s.end(), '.', ',');
    return s;
}

std::string nome_da_impressora(MachineObject* obj)
{
    if (!obj) return "";
    return obj->get_dev_name().empty() ? obj->get_dev_id() : obj->get_dev_name();
}

MachineObject* impressora(const std::string& dev_id)
{
    DeviceManager* dev = wxGetApp().getDeviceManager();
    if (!dev || dev_id.empty()) return nullptr;
    auto lista = dev->get_my_machine_list();
    auto it = lista.find(dev_id);
    return it == lista.end() ? nullptr : it->second;
}

// Impressoras deste computador (a Bambu da conta ligada e as da rede), sem as do portal: a Farm cuida delas.
std::vector<MachineObject*> impressoras_deste_computador()
{
    std::vector<MachineObject*> v;
    DeviceManager* dev = wxGetApp().getDeviceManager();
    if (!dev) return v;
    for (auto& par : dev->get_my_machine_list())
        if (par.second && !par.second->studio_do_portal && !StudioHoras::oculta(par.second->get_dev_id())) v.push_back(par.second);
    std::sort(v.begin(), v.end(), [](MachineObject* a, MachineObject* b) { return nome_da_impressora(a) < nome_da_impressora(b); });
    return v;
}

// 1.12.10: todas as deste computador, com as escondidas (o Ver impressoras mostra todas, com a caixa Mostrar)
std::vector<MachineObject*> impressoras_da_conta()
{
    std::vector<MachineObject*> v;
    DeviceManager* dev = wxGetApp().getDeviceManager();
    if (!dev) return v;
    for (auto& par : dev->get_my_machine_list())
        if (par.second && !par.second->studio_do_portal) v.push_back(par.second);
    std::sort(v.begin(), v.end(), [](MachineObject* a, MachineObject* b) { return nome_da_impressora(a) < nome_da_impressora(b); });
    return v;
}

std::string situacao_da_impressora(MachineObject* obj)
{
    if (!obj) return "Sem sinal";
    if (!obj->is_online()) return "Desligada";
    if (obj->is_in_printing_pause()) return "Pausada";
    if (obj->is_in_printing()) return "Imprimindo " + std::to_string(obj->mc_print_percent) + "%";
    return "Livre";
}
bool mesa_com_peca(MachineObject* obj);

// 1.12.18 (Hugo, 21/12/2026): na fila deste computador a impressora que terminou fica "Mesa com peça"
// até alguém confirmar a mesa limpa, igual à Farm do portal. Mandar direto não passa por aqui.
// A confirmação fica guardada pela impressão que terminou (subtask), então vale até a próxima.
static std::string chave_da_mesa(MachineObject* obj)
{
    const std::string t = obj->subtask_id_.empty() ? obj->last_subtask_id_ : obj->subtask_id_;
    return t.empty() ? std::string("sem-tarefa") : t;
}
bool mesa_com_peca(MachineObject* obj)
{
    if (!obj || !obj->is_online() || obj->is_in_printing()) return false;
    if (obj->print_status != "FINISH" && obj->print_status != "FAILED") return false;
    return wxGetApp().app_config->get("studio_mesa_limpa_" + obj->get_dev_id()) != chave_da_mesa(obj);
}
void marcar_mesa_limpa(MachineObject* obj)
{
    if (!obj) return;
    wxGetApp().app_config->set("studio_mesa_limpa_" + obj->get_dev_id(), chave_da_mesa(obj));
    wxGetApp().app_config->save();
    BOOST_LOG_TRIVIAL(info) << "studio: mesa limpa confirmada " << obj->get_dev_id() << " tarefa=" << chave_da_mesa(obj);
}
// Pergunta antes de mandar da fila. Devolve falso quando a pessoa não confirmou.
static bool confirmar_mesa_limpa(wxWindow* pai, MachineObject* obj)
{
    if (!mesa_com_peca(obj)) return true;
    MessageDialog dlg(pai, tx(nome_da_impressora(obj) + " está com a mesa com peça: a última impressão ainda não foi tirada.\n\n"
                              "Tire a peça e limpe a mesa antes de mandar a próxima."),
                      tx("Mesa com peça"), wxYES_NO | wxICON_WARNING);
    dlg.SetButtonLabel(wxID_YES, tx("✓ Mesa limpa, mandar"));
    dlg.SetButtonLabel(wxID_NO, tx("Agora não"));
    if (dlg.ShowModal() != wxID_YES) return false;
    marcar_mesa_limpa(obj);
    return true;
}

// Quem já foi visto imprimindo depois do envio (para saber que terminou quando parar). Só na memória.
std::set<std::string>& vistos_imprimindo()
{
    static std::set<std::string> s;
    return s;
}

// O envio (PrintJob) avisa a fila por aqui: progresso e erro.
class StudioProgresso : public ProgressIndicator
{
public:
    explicit StudioProgresso(std::string id) : m_id(std::move(id)) {}
    void clear_percent() override {}
    // 1.12.11 (Hugo, 19/12/2026: a linha dizia "Com erro" sem dizer por quê): guarda a mensagem e a etapa em que parou
    void show_error_info(wxString msg, int, wxString, wxString) override
    {
        std::string erro = into_u8(msg);
        if (erro.empty()) erro = "Não deu para mandar.";
        if (!m_etapa.empty() && m_etapa != erro) erro += " (etapa: " + m_etapa + ")";
        const std::string id = m_id;
        wxGetApp().CallAfter([id, erro]() { StudioMochilaPanel::marcar(id, "erro", erro); });
    }
    void set_range(int r) override { m_range = r; }
    void set_cancel_callback(CancelFn) override {}
    void set_progress(int) override {}
    // O PrintJob para em alguns casos só com o texto (sem cartão de memória, cartão só de leitura, G-code inválido):
    // esses viram erro aqui, senão a linha ficava em "Mandando..." para sempre.
    void set_status_text(const char* t) override
    {
        m_etapa = t ? t : "";
        std::string min = m_etapa;
        for (auto& c : min) c = (char) std::tolower((unsigned char) c);
        const bool parou = min.find("storage") != std::string::npos && min.find("sending") == std::string::npos;
        if (parou || (min.find("gcode") != std::string::npos && min.find("fail") != std::string::npos)) {
            const std::string id = m_id, erro = m_etapa;
            wxGetApp().CallAfter([id, erro]() { StudioMochilaPanel::marcar(id, "erro", erro); });
        }
    }
    int  get_range() const override { return m_range; }

private:
    std::string m_id, m_etapa;
    int m_range{100};
};

// 1.12.11: o motivo do erro em português, com o que fazer (a mensagem do envio vem em inglês ou é genérica)
std::string explicar_erro(const std::string& erro)
{
    std::string m = erro;
    for (auto& c : m) c = (char) std::tolower((unsigned char) c);
    auto tem = [&m](const char* x) { return m.find(x) != std::string::npos; };
    // 1.12.26: o -26 é a trava da Bambu para fatiador de fora (a rede está boa): o caminho é o portal
    if (tem("-26") || tem("barrou o envio direto"))
        return "A Bambu barrou o envio direto desta impressora para fatiadores de fora (código -26). A rede e a impressora estão "
               "boas. Toque em Mandar pelo portal: vai pela Fila da Farm, que imprime nesta impressora normalmente.";
    if (tem("retrieving printer information") || tem("informações da impressora"))
        return "A impressora ainda estava se apresentando ao Studio. Espere uns segundos e mande de novo.";
    if (tem("storage") || tem("sd card") || tem("cartão") || tem("armazenamento"))
        return "Problema no cartão de memória da impressora (faltando, cheio, só de leitura ou com defeito). Confira o cartão e mande de novo.";
    if (tem("ftp") || tem("lan") || tem("ip address") || tem("rede"))
        return "Não deu para falar com a impressora pela rede local. Confira se ela está na mesma rede e ligada, e mande de novo.";
    if (tem("timeout") || tem("tempo esgotado") || tem("demorou"))
        return "A impressora demorou para responder. Confira o sinal dela e mande de novo.";
    if (tem("not exist") || tem("não existe") || tem("not found"))
        return "O arquivo não chegou inteiro. Mande de novo; se repetir, fatie a placa outra vez.";
    if (tem("over size") || tem("too large") || tem("grande"))
        return "O arquivo é grande demais para a impressora.";
    if (tem("md5") || tem("cloud") || tem("nuvem"))
        return "A nuvem da Bambu recusou o envio. Confira se a impressora está online e ligada à conta deste computador, e mande de novo.";
    if (tem("cancel"))
        return "O envio foi cancelado.";
    if (tem("gcode") || tem("g-code"))
        return "O arquivo fatiado não é válido para esta impressora. Fatie a placa de novo.";
    return "A impressora ou a nuvem recusou o envio. Confira se ela está ligada, com sinal e com a mesa livre, e mande de novo.";
}

void ligar_o_aviso_do_envio()
{
    static bool ligado = false;
    Plater* plater = wxGetApp().plater();
    if (ligado || !plater) return;
    ligado = true;
    plater->Bind(EVT_STUDIO_FILA_ENVIADA, [](wxCommandEvent& e) {
        StudioMochilaPanel::marcar(into_u8(e.GetString()), "imprimindo");
    });
}

} // namespace

// ---- A fila deste computador (arquivo) ----

std::string StudioMochilaPanel::pasta()
{
    fs::path p = fs::path(data_dir()) / "studio_fila_local";
    boost::system::error_code ec;
    fs::create_directories(p, ec);
    return p.string();
}

std::string StudioMochilaPanel::tempo_na_tela(int s)
{
    if (s <= 0) return "";
    const int h = s / 3600, m = (s % 3600) / 60;
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%dh%02d", h, m);
    return buf;
}

std::string StudioMochilaPanel::nome_do_modelo(const std::string& modelo_id)
{
    if (modelo_id.empty()) return "";
    std::string n;
    try { n = DevPrinterConfigUtil::get_printer_display_name(modelo_id); } catch (...) {}
    return n.empty() ? modelo_id : n;
}

std::vector<StudioMochilaPanel::Item> StudioMochilaPanel::ler()
{
    std::vector<Item> v;
    try {
        boost::nowide::ifstream f((fs::path(pasta()) / "fila.json").string());
        if (!f) return v;
        json j = json::parse(f, nullptr, false);
        if (!j.is_array()) return v;
        for (const auto& x : j) {
            if (!x.is_object()) continue;
            Item it;
            it.id              = texto(x, "id");
            it.nome            = texto(x, "nome");
            it.arquivo         = texto(x, "arquivo");
            it.config          = texto(x, "config");
            it.png             = texto(x, "png");
            it.criado_em       = texto(x, "criado_em");
            it.mandado_em      = texto(x, "mandado_em");
            it.placa           = x.value("placa", 1);
            it.modelo_id       = texto(x, "modelo_id");
            it.bico            = texto(x, "bico");
            it.mesa            = x.value("mesa", 0);
            it.tempo_s         = x.value("tempo_s", 0);
            it.gramas          = x.value("gramas", 0.0);
            it.impressora_id   = texto(x, "impressora_id");
            it.impressora_nome = texto(x, "impressora_nome");
            it.situacao        = texto(x, "situacao");
            it.erro            = texto(x, "erro");
            it.terminou_em     = texto(x, "terminou_em");
            it.grupo           = texto(x, "grupo");
            it.lote_portal     = x.value("lote_portal", 0);
            it.tarefa_portal   = x.value("tarefa_portal", 0);
            it.farm_estado     = texto(x, "farm_estado");
            it.farm_msg        = texto(x, "farm_msg");
            it.farm_pct        = x.value("farm_pct", 0);
            it.confirmada      = x.value("confirmada", true);
            it.nome_placa      = texto(x, "nome_placa");
            // Fila antiga (1.12.06/07): mandado_em sem situação = foi aberta no Studio
            if (it.situacao.empty() && !it.mandado_em.empty()) it.situacao = "terminou";
            if (x.contains("filamentos") && x["filamentos"].is_array())
                for (const auto& f : x["filamentos"]) {
                    if (!f.is_object()) continue;
                    Filamento fi;
                    fi.id     = f.value("id", 0);
                    fi.tipo   = texto(f, "tipo");
                    fi.cor    = texto(f, "cor");
                    fi.gramas = f.value("gramas", 0.0);
                    it.filamentos.push_back(fi);
                }
            if (!it.arquivo.empty()) v.push_back(it);
        }
    } catch (...) {}
    return v;
}

void StudioMochilaPanel::gravar(const std::vector<Item>& itens)
{
    json j = json::array();
    for (const auto& it : itens) {
        json fs_ = json::array();
        for (const auto& f : it.filamentos)
            fs_.push_back({{"id", f.id}, {"tipo", f.tipo}, {"cor", f.cor}, {"gramas", f.gramas}});
        j.push_back({{"id", it.id}, {"nome", it.nome}, {"arquivo", it.arquivo}, {"config", it.config}, {"png", it.png},
                     {"criado_em", it.criado_em}, {"mandado_em", it.mandado_em}, {"placa", it.placa},
                     {"modelo_id", it.modelo_id}, {"bico", it.bico}, {"mesa", it.mesa}, {"tempo_s", it.tempo_s},
                     {"gramas", it.gramas}, {"filamentos", fs_}, {"impressora_id", it.impressora_id},
                     {"impressora_nome", it.impressora_nome}, {"situacao", it.situacao}, {"erro", it.erro},
                     {"terminou_em", it.terminou_em}, {"grupo", it.grupo}, {"lote_portal", it.lote_portal},
                     {"tarefa_portal", it.tarefa_portal}, {"farm_estado", it.farm_estado}, {"farm_msg", it.farm_msg},
                     {"farm_pct", it.farm_pct}, {"confirmada", it.confirmada}, {"nome_placa", it.nome_placa}});
    }
    try {
        const fs::path destino = fs::path(pasta()) / "fila.json";
        const fs::path tmp     = fs::path(pasta()) / "fila.json.tmp";
        {
            boost::nowide::ofstream f(tmp.string());
            f << j.dump(2);
        }
        boost::system::error_code ec;
        fs::rename(tmp, destino, ec);
        if (ec) {
            fs::copy_file(tmp, destino, fs::copy_options::overwrite_existing, ec);
            fs::remove(tmp, ec);
        }
    } catch (const std::exception& e) {
        BOOST_LOG_TRIVIAL(error) << "Studio: não gravou a fila deste computador: " << e.what();
    }
}

void StudioMochilaPanel::ler_do_arquivo(Item& it)
{
    mz_zip_archive z;
    mz_zip_zero_struct(&z);
    if (!open_zip_reader(&z, it.arquivo)) return;
    std::string info;
    if (ler_do_zip(z, "Metadata/slice_info.config", info)) {
        // Cada placa vem num bloco <plate>...</plate>; o arquivo da fila costuma ter só a placa mandada.
        std::vector<std::string> blocos;
        size_t p = 0;
        while ((p = info.find("<plate>", p)) != std::string::npos) {
            const size_t f = info.find("</plate>", p);
            if (f == std::string::npos) break;
            blocos.push_back(info.substr(p, f - p));
            p = f;
        }
        std::string bloco;
        for (const auto& b : blocos)
            if (metadado(b, "index") == std::to_string(it.placa)) bloco = b;
        if (bloco.empty() && !blocos.empty()) {
            bloco = blocos.front();
            const std::string idx = metadado(bloco, "index");
            if (!idx.empty()) { try { it.placa = std::stoi(idx); } catch (...) {} }
        }
        if (!bloco.empty()) {
            it.modelo_id = metadado(bloco, "printer_model_id");
            it.bico      = metadado(bloco, "nozzle_diameters");
            try { it.tempo_s = std::stoi(metadado(bloco, "prediction")); } catch (...) {}
            try { it.gramas = std::stod(metadado(bloco, "weight")); } catch (...) {}
            it.filamentos.clear();
            size_t q = 0;
            while ((q = bloco.find("<filament ", q)) != std::string::npos) {
                const size_t f = bloco.find('>', q);
                if (f == std::string::npos) break;
                const std::string tag = bloco.substr(q, f - q);
                Filamento fi;
                try { fi.id = std::stoi(atributo(tag, "id")); } catch (...) {}
                fi.tipo = atributo(tag, "type");
                fi.cor  = atributo(tag, "color");
                try { fi.gramas = std::stod(atributo(tag, "used_g")); } catch (...) {}
                if (fi.id > 0) it.filamentos.push_back(fi);
                q = f;
            }
        }
    }
    // A miniatura da placa, para o cartão e os detalhes
    std::string png;
    if (ler_do_zip(z, "Metadata/plate_" + std::to_string(it.placa) + ".png", png) && !png.empty()) {
        const fs::path destino = fs::path(pasta()) / (it.id + ".png");
        try {
            boost::nowide::ofstream f(destino.string(), std::ios::binary);
            f.write(png.data(), (std::streamsize) png.size());
            it.png = destino.string();
        } catch (...) {}
    }
    close_zip_reader(&z);
}

// 1.12.15: o miolo de pôr uma placa na fila (exporta a placa `indice`, guarda o arquivo e cria as cópias). grupo vazio =
// o grupo nasce aqui quando há mais de uma cópia.
static bool por_uma_placa_na_fila(Plater* plater, int indice, int quantidade, const std::string& grupo_dado,
                                  std::vector<StudioMochilaPanel::Item>& novos, std::string& erro);

bool StudioMochilaPanel::por_na_fila(Plater* plater, std::string* id_novo, int quantidade, std::vector<std::string>* ids)
{
    quantidade = std::max(1, std::min(quantidade, 200));
    if (!plater) return false;
    const int indice = plater->get_partplate_list().get_curr_plate_index();
    if (plater->send_gcode(indice) < 0) {
        MessageDialog dlg(wxGetApp().mainframe, _L("Abnormal print file data. Please slice again"), tx("Fila deste computador"),
                          wxOK | wxICON_ERROR);
        dlg.ShowModal();
        return false;
    }
    PrintPrepareData dados;
    plater->get_print_job_data(&dados);

    std::string projeto = into_u8(plater->get_project_name());
    if (projeto.empty()) projeto = "placa";
    const std::string id = std::to_string((long long) std::time(nullptr)) + "-" + std::to_string(indice + 1);
    std::string seguro;
    for (char c : projeto) seguro += (std::isalnum((unsigned char) c) || c == '-' || c == '_') ? c : '_';
    if (seguro.size() > 60) seguro.resize(60);
    const fs::path destino = fs::path(pasta()) / (id + "-" + seguro + ".gcode.3mf");
    const fs::path destino_cfg = fs::path(pasta()) / (id + "-" + seguro + ".config.3mf");
    boost::system::error_code ec;
    fs::copy_file(dados._3mf_path, destino, fs::copy_options::overwrite_existing, ec);
    if (ec) {
        MessageDialog dlg(wxGetApp().mainframe, tx("Não deu para guardar a placa na fila: " + ec.message()),
                          tx("Fila deste computador"), wxOK | wxICON_ERROR);
        dlg.ShowModal();
        return false;
    }
    Item it;
    it.id        = id;
    it.nome      = projeto;
    if (PartPlate* pl = plater->get_partplate_list().get_plate(indice)) it.nome_placa = pl->get_plate_name();
    it.arquivo   = destino.string();
    it.criado_em = agora_na_tela();
    it.placa     = indice + 1;
    // O arquivo de configuração vai junto no envio pela nuvem
    boost::system::error_code ec2;
    if (!dados._3mf_config_path.empty() && fs::exists(dados._3mf_config_path, ec2)) {
        fs::copy_file(dados._3mf_config_path, destino_cfg, fs::copy_options::overwrite_existing, ec2);
        if (!ec2) it.config = destino_cfg.string();
    }
    if (PartPlate* placa = plater->get_partplate_list().get_plate(indice))
        it.mesa = (int) placa->get_bed_type(true);
    ler_do_arquivo(it);

    auto itens = ler();
    // As cópias usam o mesmo arquivo; o arquivo só sai da pasta quando a última cópia sai da fila.
    if (quantidade > 1) it.grupo = id;
    for (int k = 1; k <= quantidade; ++k) {
        Item c = it;
        if (k > 1) c.id = id + "-" + std::to_string(k);
        itens.push_back(c);
        if (ids) ids->push_back(c.id);
    }
    gravar(itens);
    avisar();
    if (id_novo) {
        *id_novo = id;
        return true;
    }

    int esperando = 0;
    for (const auto& x : itens)
        if (x.situacao.empty()) ++esperando;
    MessageDialog dlg(wxGetApp().mainframe,
                      tx((quantidade > 1 ? std::to_string(quantidade) + " cópias da placa " : "A placa ") + std::to_string(indice + 1) +
                         " de " + projeto + (quantidade > 1 ? " entraram" : " entrou") + " na fila deste computador. " +
                         "Agora são " + std::to_string(esperando) + " na fila.\n\nPara mandar, abra a aba Mochila de Nerd 3D."),
                      tx("Fila deste computador"), wxOK | wxICON_INFORMATION);
    dlg.ShowModal();
    return true;
}

static bool por_uma_placa_na_fila(Plater* plater, int indice, int quantidade, const std::string& grupo_dado,
                                  std::vector<StudioMochilaPanel::Item>& novos, std::string& erro)
{
    using Item = StudioMochilaPanel::Item;
    if (plater->send_gcode(indice) < 0) {
        erro = "A placa " + std::to_string(indice + 1) + " não está fatiada direito. Fatie de novo.";
        return false;
    }
    PrintPrepareData dados;
    plater->get_print_job_data(&dados);
    std::string projeto = into_u8(plater->get_project_name());
    if (projeto.empty()) projeto = "placa";
    const std::string id = std::to_string((long long) std::time(nullptr)) + "-" + std::to_string(indice + 1);
    std::string seguro;
    for (char c : projeto) seguro += (std::isalnum((unsigned char) c) || c == '-' || c == '_') ? c : '_';
    if (seguro.size() > 60) seguro.resize(60);
    const fs::path destino     = fs::path(StudioMochilaPanel::pasta()) / (id + "-" + seguro + ".gcode.3mf");
    const fs::path destino_cfg = fs::path(StudioMochilaPanel::pasta()) / (id + "-" + seguro + ".config.3mf");
    boost::system::error_code ec;
    fs::copy_file(dados._3mf_path, destino, fs::copy_options::overwrite_existing, ec);
    if (ec) {
        erro = "Não deu para guardar a placa " + std::to_string(indice + 1) + " na fila: " + ec.message();
        return false;
    }
    Item it;
    it.id        = id;
    it.nome      = projeto;
    if (PartPlate* pl = plater->get_partplate_list().get_plate(indice)) it.nome_placa = pl->get_plate_name();
    it.arquivo   = destino.string();
    it.criado_em = agora_na_tela();
    it.placa     = indice + 1;
    boost::system::error_code ec2;
    if (!dados._3mf_config_path.empty() && fs::exists(dados._3mf_config_path, ec2)) {
        fs::copy_file(dados._3mf_config_path, destino_cfg, fs::copy_options::overwrite_existing, ec2);
        if (!ec2) it.config = destino_cfg.string();
    }
    if (PartPlate* placa = plater->get_partplate_list().get_plate(indice))
        it.mesa = (int) placa->get_bed_type(true);
    StudioMochilaPanel::ler_do_arquivo(it);
    it.grupo = grupo_dado.empty() ? (quantidade > 1 ? id : std::string()) : grupo_dado;
    for (int k = 1; k <= quantidade; ++k) {
        Item c = it;
        if (k > 1) c.id = id + "-" + std::to_string(k);
        novos.push_back(c);
    }
    return true;
}

bool StudioMochilaPanel::por_placas_na_fila(Plater* plater, const std::vector<int>& placas, int quantidade,
                                            std::vector<std::string>* ids, bool calado)
{
    quantidade = std::max(1, std::min(quantidade, 200));
    if (!plater || placas.empty()) return false;
    const std::string grupo = (placas.size() > 1 || quantidade > 1)
                                  ? std::to_string((long long) std::time(nullptr)) + "-g" + std::to_string(placas.front() + 1)
                                  : std::string();
    std::vector<Item> novos;
    std::string erro;
    for (int idx : placas)
        if (!por_uma_placa_na_fila(plater, idx, quantidade, grupo, novos, erro)) {
            // O que já foi copiado não fica largado na pasta
            boost::system::error_code ec;
            for (const auto& x : novos) {
                fs::remove(fs::path(x.arquivo), ec);
                if (!x.config.empty()) fs::remove(fs::path(x.config), ec);
            }
            MessageDialog dlg(wxGetApp().mainframe, tx(erro), tx("Fila deste computador"), wxOK | wxICON_ERROR);
            dlg.ShowModal();
            return false;
        }
    auto itens = ler();
    for (const auto& c : novos) {
        itens.push_back(c);
        if (ids) ids->push_back(c.id);
    }
    gravar(itens);
    avisar();
    if (calado) return true;
    int esperando = 0;
    for (const auto& x : itens)
        if (x.situacao.empty()) ++esperando;
    std::string o_que = placas.size() > 1 ? std::to_string(placas.size()) + " placas" : "A placa " + std::to_string(placas.front() + 1);
    if (quantidade > 1) o_que += " (" + std::to_string(quantidade) + " cópias de cada)";
    MessageDialog dlg(wxGetApp().mainframe,
                      tx(o_que + " de " + (novos.empty() ? std::string() : novos.front().nome) + (placas.size() > 1 ? " entraram" : " entrou") +
                         " na fila deste computador, num grupo só. Agora são " + std::to_string(esperando) +
                         " na fila.\n\nPara mandar, abra a aba Mochila de Nerd 3D."),
                      tx("Fila deste computador"), wxOK | wxICON_INFORMATION);
    dlg.ShowModal();
    return true;
}

std::string StudioMochilaPanel::nome_do_envio(const std::string& projeto, const std::string& nome_placa, int placa)
{
    const std::string p = projeto.empty() ? std::string("placa") : projeto;
    std::string n = nome_placa;
    while (!n.empty() && std::isspace((unsigned char) n.back())) n.pop_back();
    while (!n.empty() && std::isspace((unsigned char) n.front())) n.erase(n.begin());
    return n.empty() ? p + "_plate_" + std::to_string(std::max(1, placa)) : p + " - " + n;
}

void StudioMochilaPanel::avisar()
{
    if (StudioMochilaPanel* p = aba_aberta().get())
        p->CallAfter([p]() { p->atualizar(); });
}

void StudioMochilaPanel::marcar(const std::string& id, const std::string& situacao, const std::string& erro)
{
    if (id.empty()) return;
    auto itens = ler();
    bool achou = false;
    std::string impressora;
    for (auto& x : itens)
        if (x.id == id) {
            achou      = true;
            impressora = x.impressora_nome;
            x.situacao = situacao;
            x.erro     = erro;
            if (situacao == "terminou" || situacao == "erro") x.terminou_em = agora_na_tela();
        }
    if (!achou) return;
    // 1.12.27 (Hugo, 29/12/2026: "Mesmo erro de sempre"): desde o firmware 01.09 da A1 a Bambu recusa o envio direto de
    // fatiador de fora (-26), na nuvem e na rede local. Com a conta do portal, a fila manda sozinha a mesma placa para a
    // mesma impressora pela Fila da Farm, sem a janela de erro; só uma vez por placa, para não ficar repetindo.
    if (situacao == "erro" && erro.find("-26") != std::string::npos) {
        static std::set<std::string> desviadas;
        std::string dev;
        for (const auto& x : itens)
            if (x.id == id) dev = x.impressora_id;
        NetworkAgent* agente = wxGetApp().getAgent();
        const bool marca = dev.empty() || dev.rfind("PORT:", 0) == 0 || dev.rfind("ANYC", 0) == 0 || dev.rfind("REDE", 0) == 0;
        if (!marca && agente && agente->is_user_login(ORCA_CLOUD_PROVIDER) && !desviadas.count(id)) {
            desviadas.insert(id);
            BOOST_LOG_TRIVIAL(warning) << "studio: -26 da Bambu, a fila manda pelo portal dev=" << dev;
            gravar(itens);
            avisar();
            mandar_ao_portal({id}, "estas", dev, [id, erro](bool ok, std::string msg) {
                if (ok) return;
                const std::string tudo = erro + "\n\nO Studio tentou mandar pelo portal e também não deu: " + msg;
                StudioMochilaPanel::marcar(id, "erro", tudo);
            });
            return;
        }
    }
    gravar(itens);
    avisar();
    if (situacao == "erro")   // 1.12.17: com o botão Mandar o erro para o portal
        StudioMN::oferecer_erro("Fila deste computador", "Não deu para mandar para a impressora.\n\n" + erro, impressora);
}

// ---- A janela "Mandar para a impressora" ----

namespace {

struct Bandeja {
    int ams = -1, slot = -1;   // ams 255 = carretel externo
    std::string tipo, cor, nome;
    int sobra_pct = -1, peso = 0;   // 1.12.11: quanto sobra (0-100, -1 sem leitura) e o peso do rolo cheio (g)
    std::string letra() const
    {
        if (ams == VIRTUAL_TRAY_MAIN_ID || ams < 0) return "Ext";
        if (ams >= 128) return "H" + std::to_string(ams - 127);
        return std::string(1, char('A' + ams)) + std::to_string(slot + 1);
    }
    int sobra_g() const { return sobra_pct > 0 && peso > 0 ? peso * sobra_pct / 100 : -1; }
};

// 1.12.11 (Hugo, 19/12/2026): o rolo escolhido para cada cor fica lembrado por impressora
// (studio_rolos.json: { "dev_id": { "PETG|#5B5A2E": "0:0" } }).
json& rolos_lembrados()
{
    static json j;
    static bool lido = false;
    if (!lido) {
        lido = true;
        boost::nowide::ifstream f((fs::path(data_dir()) / "studio_rolos.json").string());
        try { if (f) f >> j; } catch (...) { j = json::object(); }
        if (!j.is_object()) j = json::object();
    }
    return j;
}

std::string chave_da_cor(const std::string& tipo, const std::string& cor)
{
    std::string c = cor;
    for (auto& x : c) x = (char) std::toupper((unsigned char) x);
    return tipo + "|" + c.substr(0, std::min<size_t>(c.size(), 7));
}

void lembrar_rolo(const std::string& dev_id, const std::string& tipo, const std::string& cor, int ams, int slot)
{
    json& j = rolos_lembrados();
    j[dev_id][chave_da_cor(tipo, cor)] = std::to_string(ams) + ":" + std::to_string(slot);
    boost::nowide::ofstream f((fs::path(data_dir()) / "studio_rolos.json").string());
    if (f) f << j.dump();
}

bool rolo_lembrado(const std::string& dev_id, const std::string& tipo, const std::string& cor, int& ams, int& slot)
{
    const json& j = rolos_lembrados();
    if (!j.contains(dev_id) || !j[dev_id].is_object()) return false;
    const std::string k = chave_da_cor(tipo, cor);
    if (!j[dev_id].contains(k) || !j[dev_id][k].is_string()) return false;
    const std::string v = j[dev_id][k].get<std::string>();
    const auto p = v.find(':');
    if (p == std::string::npos) return false;
    try { ams = std::stoi(v.substr(0, p)); slot = std::stoi(v.substr(p + 1)); } catch (...) { return false; }
    return true;
}

std::vector<Bandeja> bandejas(MachineObject* obj)
{
    std::vector<Bandeja> v;
    Bandeja externo;
    externo.ams  = VIRTUAL_TRAY_MAIN_ID;
    externo.slot = 0;
    externo.nome = "Carretel externo";
    // 1.12.11: o carretel externo com o que a impressora informa (cor e material)
    if (obj && obj->vt_slot.size() > 0) {
        const DevAmsTray& vt = obj->vt_slot[0];
        if (vt.is_tray_info_ready()) {
            externo.tipo = vt.get_display_filament_type().empty() ? vt.m_fila_type : vt.get_display_filament_type();
            externo.cor  = vt.color;
            if (!externo.tipo.empty()) externo.nome = "Carretel externo - " + externo.tipo;
        }
    }
    if (obj && obj->GetFilaSystem()) {
        for (auto& a : obj->GetFilaSystem()->GetAmsList()) {
            if (!a.second) continue;
            int ams_id = -1;
            try { ams_id = std::stoi(a.second->GetAmsId()); } catch (...) { continue; }
            for (auto& t : a.second->GetTrays()) {
                DevAmsTray* tr = t.second;
                if (!tr || !tr->is_tray_info_ready()) continue;
                Bandeja b;
                b.ams = ams_id;
                try { b.slot = std::stoi(tr->id); } catch (...) { continue; }
                b.tipo = tr->get_display_filament_type();
                if (b.tipo.empty()) b.tipo = tr->m_fila_type;
                b.cor  = tr->color;
                b.nome = "AMS " + std::to_string(ams_id < 128 ? ams_id + 1 : ams_id - 127) + " - " + std::to_string(b.slot + 1) + " - " + b.tipo;
                b.sobra_pct = tr->remain;
                try { b.peso = tr->weight.empty() ? 0 : std::stoi(tr->weight); } catch (...) { b.peso = 0; }
                v.push_back(b);
            }
        }
    }
    v.push_back(externo);
    return v;
}

int distancia(const std::string& a, const std::string& b)
{
    int r1, g1, b1, r2, g2, b2;
    if (!cor_rgb(a, r1, g1, b1) || !cor_rgb(b, r2, g2, b2)) return 500;
    return std::abs(r1 - r2) + std::abs(g1 - g2) + std::abs(b1 - b2);
}

std::string maiusculas(std::string s)
{
    for (auto& c : s) c = (char) std::toupper((unsigned char) c);
    return s;
}

std::string situacao_da_marca(const StudioMarcas::Impressora& m)
{
    if (m.situacao == "imprimindo") return "imprimindo " + std::to_string(int(m.progresso)) + "%";
    if (m.situacao == "pausada") return "pausada " + std::to_string(int(m.progresso)) + "%";
    if (m.situacao == "desligada") return "desligada ou sem sinal";
    if (m.situacao == "terminou") return "terminou";
    if (m.situacao == "erro") return "com erro";
    if (m.situacao == "sem_leitura") return "manda arquivo (a marca não passa a situação)";
    return "livre";
}

bool eh_marca(const std::string& chave) { return chave.rfind("ANYC", 0) == 0 || chave.rfind("REDE", 0) == 0; }

bool marca_da_chave(const std::string& chave, StudioMarcas::Impressora& saida)
{
    if (!eh_marca(chave)) return false;
    for (const auto& m : StudioMarcas::impressoras())
        if (m.chave == chave) { saida = m; return true; }
    return false;
}

// 1.12.12 (Hugo, 20/12/2026: "no formato que eles já fazem na hora de imprimir"): as cores usam as peças do próprio
// Imprimir placa do Orca (MaterialItem e AmsMapingPopup); a Origem vem antes da impressora.
class StudioMandarDialog : public wxDialog
{
public:
    StudioMandarDialog(wxWindow* pai, const StudioMochilaPanel::Item& item, const std::string& preferida)
        : wxDialog(pai, wxID_ANY, tx("Mandar para a impressora"), wxDefaultPosition, wxDefaultSize, wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER)
        , m_item(item)
    {
        const int b = FromDIP(14);
        auto* raiz = new wxBoxSizer(wxVERTICAL);

        // Resumo da placa
        auto* topo = new wxBoxSizer(wxHORIZONTAL);
        if (!item.png.empty()) {
            wxImage img;
            if (img.LoadFile(tx(item.png), wxBITMAP_TYPE_PNG)) {
                img.Rescale(FromDIP(72), FromDIP(72), wxIMAGE_QUALITY_HIGH);
                topo->Add(new wxStaticBitmap(this, wxID_ANY, wxBitmap(img)), 0, wxRIGHT, b);
            }
        }
        auto* tt = new wxBoxSizer(wxVERTICAL);
        auto* nome = new wxStaticText(this, wxID_ANY, tx(item.nome_placa.empty() ? item.nome + " - Placa " + std::to_string(item.placa) : item.nome + " - " + item.nome_placa));
        nome->SetFont(nome->GetFont().Bold().Scaled(1.15f));
        tt->Add(nome);
        std::string linha = "Já fatiado";
        if (!item.modelo_id.empty()) linha += " para " + StudioMochilaPanel::nome_do_modelo(item.modelo_id);
        if (!item.bico.empty()) linha += " - bico " + item.bico + " mm";
        if (item.tempo_s > 0) linha += " - " + StudioMochilaPanel::tempo_na_tela(item.tempo_s);
        if (item.gramas > 0) linha += " - " + gramas_na_tela(item.gramas);
        tt->Add(new wxStaticText(this, wxID_ANY, tx(linha)), 0, wxTOP, FromDIP(4));
        auto* nao = new wxStaticText(this, wxID_ANY, tx("Não fatia de novo: manda o arquivo que está na fila."));
        nao->SetForegroundColour(VERDE);
        tt->Add(nao, 0, wxTOP, FromDIP(4));
        topo->Add(tt, 1, wxALIGN_CENTER_VERTICAL);
        raiz->Add(topo, 0, wxEXPAND | wxALL, b);
        raiz->Add(new wxStaticLine(this), 0, wxEXPAND | wxLEFT | wxRIGHT, b);

        // 1.12.11: no molde do Imprimir placa: a impressora numa caixa de escolha, embaixo os rolos e as opções
        auto* meio = new wxBoxSizer(wxVERTICAL);
        auto* ti = new wxStaticText(this, wxID_ANY, tx("Impressora"));
        ti->SetFont(ti->GetFont().Bold());
        meio->Add(ti, 0, wxBOTTOM, FromDIP(6));
        // 1.12.12 (Hugo, 20/12/2026): a Origem vem antes (Todas, Portal, Conta Bambu, Na rede, Anycubic) e a lista
        // fica de A a Z pelo nome; "Livres primeiro" põe as livres no alto. A última origem usada fica lembrada.
        auto* lo = new wxBoxSizer(wxHORIZONTAL);
        auto* to_ = new wxStaticText(this, wxID_ANY, tx("Origem:"));
        to_->SetForegroundColour(CINZA);
        lo->Add(to_, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
        m_seg = new wxBoxSizer(wxHORIZONTAL);
        lo->Add(m_seg, 0, wxALIGN_CENTER_VERTICAL);
        lo->AddStretchSpacer();
        m_livres = new wxCheckBox(this, wxID_ANY, tx("Livres primeiro"));
        lo->Add(m_livres, 0, wxALIGN_CENTER_VERTICAL);
        meio->Add(lo, 0, wxEXPAND | wxBOTTOM, FromDIP(8));
        m_lista = new StudioEscolha(this, wxID_ANY, wxDefaultPosition, wxSize(FromDIP(640), -1));
        meio->Add(m_lista, 0, wxEXPAND);
        m_fora = new wxStaticText(this, wxID_ANY, wxEmptyString);
        m_fora->SetForegroundColour(CINZA);
        meio->Add(m_fora, 0, wxTOP, FromDIP(4));

        auto* lt = new wxBoxSizer(wxHORIZONTAL);
        m_titulo_cores = new wxStaticText(this, wxID_ANY, tx("Mapeamento de filamento AMS"));
        m_titulo_cores->SetFont(m_titulo_cores->GetFont().Bold());
        lt->Add(m_titulo_cores, 0, wxALIGN_CENTER_VERTICAL);
        lt->AddStretchSpacer();
        m_atualizar = new wxStaticText(this, wxID_ANY, tx("Atualizar os rolos"));
        m_atualizar->SetForegroundColour(LARANJA);
        m_atualizar->SetCursor(wxCursor(wxCURSOR_HAND));
        m_atualizar->SetMinSize(wxSize(m_atualizar->GetTextExtent(m_atualizar->GetLabel()).x + FromDIP(12), -1));
        m_atualizar->Bind(wxEVT_LEFT_UP, [this](wxMouseEvent&) { ler_rolos(true); });
        lt->Add(m_atualizar, 0, wxALIGN_CENTER_VERTICAL);
        meio->Add(lt, 0, wxEXPAND | wxTOP, FromDIP(14));
        m_cores = new wxFlexGridSizer(0, 10, FromDIP(8), FromDIP(8));
        meio->Add(m_cores, 0, wxEXPAND | wxTOP, FromDIP(8));
        m_rolos_msg = new wxStaticText(this, wxID_ANY, wxEmptyString);
        meio->Add(m_rolos_msg, 0, wxEXPAND | wxTOP, FromDIP(8));

        auto* to = new wxStaticText(this, wxID_ANY, tx("Opções da impressora"));
        to->SetFont(to->GetFont().Bold());
        meio->Add(to, 0, wxTOP | wxBOTTOM, FromDIP(10));
        auto* opc = new wxGridSizer(2, FromDIP(6), FromDIP(20));
        m_nivelar   = new wxCheckBox(this, wxID_ANY, tx("Nivelar a mesa"));
        m_timelapse = new wxCheckBox(this, wxID_ANY, tx("Timelapse"));
        m_fluxo     = new wxCheckBox(this, wxID_ANY, tx("Calibrar o fluxo"));
        m_nivelar->SetValue(true);
        opc->Add(m_nivelar);
        opc->Add(m_timelapse);
        opc->Add(m_fluxo);
        meio->Add(opc, 0);
        raiz->Add(meio, 1, wxEXPAND | wxALL, b);

        raiz->Add(new wxStaticLine(this), 0, wxEXPAND | wxLEFT | wxRIGHT, b);
        auto* botoes = new wxBoxSizer(wxHORIZONTAL);
        m_ok = new wxButton(this, wxID_OK, tx("Mandar agora"));
        m_ok->SetBackgroundColour(LARANJA);
        m_ok->SetForegroundColour(*wxWHITE);
        botoes->Add(m_ok, 0, wxRIGHT, FromDIP(8));
        botoes->Add(new wxButton(this, wxID_CANCEL, tx("Cancelar")), 0);
        raiz->Add(botoes, 0, wxALL, b);
        SetSizerAndFit(raiz);
        SetMinSize(wxSize(FromDIP(760), -1));

        // Só as deste computador do mesmo modelo
        std::string fora;
        int n_fora = 0;
        std::set<std::string> modelos_fora;
        std::string pref = preferida;
        for (MachineObject* obj : impressoras_deste_computador()) {
            const bool serve = m_item.modelo_id.empty() || obj->printer_type == m_item.modelo_id;
            if (!serve) {
                fora += (fora.empty() ? "" : "\n") + nome_da_impressora(obj) + " (" + StudioMochilaPanel::nome_do_modelo(obj->printer_type) + ")";
                modelos_fora.insert(StudioMochilaPanel::nome_do_modelo(obj->printer_type));
                ++n_fora;
                continue;
            }
            const std::string sit = situacao_da_impressora(obj);
            m_todas.push_back({obj->get_dev_id(), nome_da_impressora(obj) + " - " + sit + " - pela conta Bambu", nome_da_impressora(obj),
                               "bambu", sit.rfind("Livre", 0) == 0});
        }
        // 1.12.09 (Hugo, 18/12/2026: "tenho várias A1 e não carrega nenhuma"): as do portal também, do mesmo modelo.
        // Vão pelo portal, como um Imprimir agora naquela impressora (a Farm cuida das cores e da fila dela).
        {
            std::vector<MachineObject*> do_portal;
            if (DeviceManager* dev = wxGetApp().getDeviceManager())
                for (auto& par : dev->get_my_machine_list())
                    if (par.second && (par.second->studio_do_portal || par.second->studio_tambem_no_portal) &&
                        par.second->studio_e_bambu() && !StudioHoras::oculta(par.second->get_dev_id()))
                        do_portal.push_back(par.second);
            std::sort(do_portal.begin(), do_portal.end(),
                      [](MachineObject* a, MachineObject* b) { return nome_da_impressora(a) < nome_da_impressora(b); });
            for (MachineObject* obj : do_portal) {
                const bool serve = m_item.modelo_id.empty() || obj->printer_type.empty() || obj->printer_type == m_item.modelo_id;
                if (!serve) continue;
                const std::string chave = "PORT:" + obj->get_dev_id();
                if ((obj->studio_do_portal && obj->get_dev_id() == preferida) || preferida == chave) pref = chave;
                std::string sit = obj->studio_situacao.empty() ? situacao_da_impressora(obj) : obj->studio_situacao;
                if (!obj->is_online()) sit = "Desligada";
                m_todas.push_back({chave, nome_da_impressora(obj) + " - " + sit + " - pelo portal", nome_da_impressora(obj), "portal",
                                   sit.rfind("Livre", 0) == 0});
            }
        }
        // 1.12.09: Anycubic e as outras marcas (o Studio não sabe o modelo delas pelo arquivo: a pessoa confere)
        bool tem_marca = false;
        for (const auto& m : StudioMarcas::impressoras()) {
            if (StudioHoras::oculta(m.chave)) continue;
            const std::string sit = situacao_da_marca(m);
            m_todas.push_back({m.chave, m.nome + " - " + m.marca + " - " + sit, m.nome, m.chave.rfind("ANYC", 0) == 0 ? "anycubic" : "rede",
                               sit.rfind("Livre", 0) == 0});
            tem_marca = true;
        }
        std::string aviso;
        if (n_fora > 0) {
            std::string mods;
            for (const auto& x : modelos_fora) mods += (mods.empty() ? "" : ", ") + x;
            aviso = std::to_string(n_fora) + (n_fora == 1 ? " impressora não serve" : " impressoras não servem") + " para este arquivo (" + mods +
                    ") - pare o mouse aqui para ver quais.";
            m_fora->SetToolTip(tx("Não servem para este arquivo:\n" + fora));
        }
        if (tem_marca)
            aviso += std::string(aviso.empty() ? "" : "\n") + "Anycubic e outras marcas aparecem todas: confira se o arquivo foi fatiado para a escolhida.";
        if (!aviso.empty()) m_fora->SetLabel(tx(aviso));
        if (m_todas.empty()) {
            m_vazio = true;
            m_lista->Append(tx(m_item.modelo_id.empty() ? "Nenhuma impressora ligada (neste computador ou no portal)."
                                                        : "Nenhuma " + StudioMochilaPanel::nome_do_modelo(m_item.modelo_id) +
                                                              " ligada (neste computador ou no portal)."));
            m_lista->Disable();
            m_ok->Disable();
        }
        m_lista->Bind(wxEVT_CHOICE, [this](wxCommandEvent&) { ler_rolos(true); });
        m_timer.SetOwner(this);
        Bind(wxEVT_TIMER, [this](wxTimerEvent&) { tique(); }, m_timer.GetId());
        Bind(EVT_SET_FINISH_MAPPING, &StudioMandarDialog::rolo_escolhido, this);
        if (!m_todas.empty()) {
            // A origem: a da preferida; senão a última usada; senão Todas
            m_origem = wxGetApp().app_config ? wxGetApp().app_config->get("studio_origem_mandar") : "";
            for (const auto& o : m_todas)
                if (!pref.empty() && o.chave == pref) m_origem = o.origem;
            m_livres->SetValue(wxGetApp().app_config && wxGetApp().app_config->get("studio_livres_primeiro") == "1");
            m_livres->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent&) {
                if (wxGetApp().app_config) wxGetApp().app_config->set("studio_livres_primeiro", m_livres->GetValue() ? "1" : "0");
                preencher(escolhida());
            });
            montar_origens();
            preencher(pref);
        } else {
            m_livres->Hide();
            ler_rolos(true);
        }
        studio_tema_vivo(this);
        CentreOnParent();
    }

    ~StudioMandarDialog() override { m_timer.Stop(); }

    // 1.12.12: os botões de Origem, só os que têm impressora, com quantas tem cada
    void montar_origens()
    {
        m_seg->Clear(true);
        static const std::vector<std::pair<std::string, std::string>> nomes = {
            {"", "Todas"}, {"portal", "Portal Mochila de Nerd"}, {"bambu", "Conta Bambu"}, {"rede", "Na rede"}, {"anycubic", "Anycubic"}};
        bool achou = false;
        for (const auto& n : nomes) {
            int q = 0;
            for (const auto& o : m_todas)
                if (n.first.empty() || o.origem == n.first) ++q;
            if (q == 0) continue;
            if (n.first == m_origem) achou = true;
            const bool on = n.first == m_origem;
            auto* b = new wxStaticText(this, wxID_ANY, tx(" " + n.second + " " + std::to_string(q) + " "), wxDefaultPosition, wxDefaultSize,
                                       wxALIGN_CENTRE_HORIZONTAL);
            b->SetBackgroundColour(on ? LARANJA : wxColour(241, 242, 245));
            b->SetForegroundColour(on ? *wxWHITE : wxColour(59, 66, 82));
            if (on) b->SetFont(b->GetFont().Bold());
            b->SetCursor(wxCursor(wxCURSOR_HAND));
            b->SetMinSize(wxSize(b->GetTextExtent(b->GetLabel()).x + FromDIP(16), FromDIP(26)));
            const std::string chave = n.first;
            b->Bind(wxEVT_LEFT_UP, [this, chave](wxMouseEvent&) {
                m_origem = chave;
                if (wxGetApp().app_config) wxGetApp().app_config->set("studio_origem_mandar", chave);
                const std::string manter = escolhida();
                CallAfter([this, manter]() { montar_origens(); preencher(manter); });
            });
            m_seg->Add(b, 0, wxRIGHT, FromDIP(2));
        }
        if (!achou && !m_origem.empty()) { m_origem.clear(); montar_origens(); return; }
        Layout();
    }

    // 1.12.12: a lista da origem escolhida, de A a Z pelo nome (as livres no alto, se marcado)
    void preencher(const std::string& manter)
    {
        std::vector<const Opcao*> v;
        for (const auto& o : m_todas)
            if (m_origem.empty() || o.origem == m_origem) v.push_back(&o);
        const bool livres = m_livres && m_livres->GetValue();
        std::stable_sort(v.begin(), v.end(), [livres](const Opcao* a, const Opcao* b) {
            if (livres && a->livre != b->livre) return a->livre;
            const std::string na = maiusculas(a->nome), nb = maiusculas(b->nome);
            if (na != nb) return na < nb;
            return a->origem < b->origem;
        });
        m_ids.clear();
        m_lista->Clear();
        int sel = 0;
        for (const Opcao* o : v) {
            if (o->chave == manter) sel = (int) m_ids.size();
            m_ids.push_back(o->chave);
            m_lista->Append(tx(o->rotulo));
        }
        if (!m_ids.empty()) m_lista->SetSelection(sel);
        ler_rolos(true);
    }

    // 1.12.12: clicou no quadradinho de um filamento: abre a mesma janelinha da AMS do Imprimir placa do Orca
    void abrir_rolos(size_t k)
    {
        const std::string chave = escolhida();
        if (chave.rfind("PORT:", 0) == 0 || k >= m_itens.size() || k >= m_item.filamentos.size()) return;
        MachineObject* obj = impressora(chave);
        if (!obj) return;
        if (!m_popup) {
            m_popup = new AmsMapingPopup(this);
            m_popup->EnableExtMappingFilaTypeCheck(false);
        }
        if (m_popup->IsShown()) return;
        for (auto* it : m_itens) it->on_normal();
        m_itens[k]->on_selected();
        std::vector<FilamentInfo> res;
        for (size_t j = 0; j < m_item.filamentos.size() && j < m_sel.size(); ++j) {
            FilamentInfo fi;
            fi.id    = (int) j;
            fi.type  = m_item.filamentos[j].tipo;
            fi.color = m_item.filamentos[j].cor;
            const int s = m_sel[j];
            if (s >= 0 && s < (int) m_bandejas.size()) {
                const Bandeja& bj = m_bandejas[s];
                fi.ams_id  = std::to_string(bj.ams);
                fi.slot_id = std::to_string(bj.slot);
                fi.tray_id = bj.ams == VIRTUAL_TRAY_MAIN_ID ? VIRTUAL_TRAY_MAIN_ID : bj.ams * 4 + bj.slot;
            } else {
                fi.tray_id = -1;
            }
            res.push_back(fi);
        }
        wxPoint pos = m_itens[k]->ClientToScreen(wxPoint(0, 0));
        pos.y += m_itens[k]->GetRect().height;
        m_popup->Move(pos);
        m_popup->set_show_type(ShowType::RIGHT);
        m_popup->set_parent_item(m_itens[k]);
        m_popup->set_current_filament_id((int) k);
        m_popup->set_tag_texture(m_item.filamentos[k].tipo);
        m_popup->set_send_win(this);
        m_popup->update(obj, res, false);
        m_popup->Popup();
    }

    // A janelinha da AMS devolve "r|g|b|a|nome|filamento|ams|slot"
    void rolo_escolhido(wxCommandEvent& e)
    {
        const wxArrayString p = wxSplit(e.GetString(), '|');
        if (p.size() != 8) return;
        const size_t k   = (size_t) wxAtoi(p[5]);
        const int    ams = wxAtoi(p[6]), slot = wxAtoi(p[7]);
        if (k >= m_sel.size() || k >= m_itens.size()) return;
        for (int i = 0; i < (int) m_bandejas.size(); ++i)
            if (m_bandejas[i].ams == ams && m_bandejas[i].slot == slot) { m_sel[k] = i; break; }
        mostrar_rolo(k);
        for (auto* it : m_itens) it->on_normal();
        conferir_rolos();
    }

    // O rolo escolhido embaixo do quadradinho (cor e A1, A2... Ext)
    void mostrar_rolo(size_t k)
    {
        if (k >= m_itens.size() || k >= m_sel.size()) return;
        const int s = m_sel[k];
        if (s < 0 || s >= (int) m_bandejas.size()) { m_itens[k]->reset_ams_info(); return; }
        const Bandeja& bj = m_bandejas[s];
        m_itens[k]->set_ams_info(bj.cor.empty() ? wxColour(255, 255, 255) : cor_wx(bj.cor), tx(bj.letra()));
        std::string dica = "Cor " + std::to_string(m_item.filamentos[k].id) + " do arquivo: " + m_item.filamentos[k].tipo;
        if (m_item.filamentos[k].gramas > 0) dica += " - " + gramas_na_tela(m_item.filamentos[k].gramas);
        dica += "\nRolo " + bj.letra() + (bj.tipo.empty() ? "" : " - " + bj.tipo);
        if (bj.sobra_g() > 0) dica += " (sobra ~" + std::to_string(bj.sobra_g()) + " g)";
        m_itens[k]->SetToolTip(tx(dica));
    }

    std::string escolhida() const
    {
        const int s = m_lista->GetSelection();
        return (s >= 0 && s < (int) m_ids.size()) ? m_ids[s] : std::string();
    }

    // Monta o mapa da AMS e chama o envio. Devolve o motivo quando não deu para começar.
    std::string mandar()
    {
        const std::string dev_id = escolhida();
        if (dev_id.rfind("ANYC", 0) == 0 || dev_id.rfind("REDE", 0) == 0) return mandar_marca(dev_id);
        if (dev_id.rfind("PORT:", 0) == 0) return mandar_pelo_portal(dev_id.substr(5));
        MachineObject* obj = impressora(dev_id);
        if (!obj) return "A impressora não está mais ligada a este computador.";
        if (!obj->is_online()) return nome_da_impressora(obj) + " está desligada ou sem sinal.";
        if (obj->is_in_printing()) return nome_da_impressora(obj) + " está imprimindo agora.";
        // A impressora recém escolhida ainda não mandou o estado completo (versão, cartão de memória,
        // a chave do envio): mandar já assim dá o -3140 da Bambu ("Obtendo informações da impressora").
        // Espera até 20 s com a tela respondendo, como o Imprimir placa do Orca faz.
        if (!obj->is_info_ready()) {
            if (DeviceManager* dev = wxGetApp().getDeviceManager())
                if (dev->get_selected_machine() != obj) dev->set_selected_machine(dev_id);
            wxBusyInfo espera(tx("Conectando a " + nome_da_impressora(obj) + "..."), wxGetApp().mainframe);
            const wxLongLong ate = wxGetLocalTimeMillis() + 20000;
            while (wxGetLocalTimeMillis() < ate) {
                wxTheApp->Yield(true);
                wxMilliSleep(100);
                obj = impressora(dev_id);
                if (!obj) return "A impressora não está mais ligada a este computador.";
                if (obj->is_info_ready()) break;
            }
            BOOST_LOG_TRIVIAL(info) << "studio: fila esperou a impressora " << dev_id << " pronta=" << obj->is_info_ready();
            if (!obj->is_info_ready())
                return nome_da_impressora(obj) + " ainda está passando as informações para o Studio. Tente de novo em alguns segundos.";
            if (obj->is_in_printing()) return nome_da_impressora(obj) + " está imprimindo agora.";
        }
        boost::system::error_code ec;
        if (!fs::exists(m_item.arquivo, ec)) return "O arquivo desta placa não está mais na pasta da fila.";
        Plater* plater = wxGetApp().plater();
        if (!plater) return "O Studio ainda está abrindo.";
        ligar_o_aviso_do_envio();

        auto job = std::make_shared<PrintJob>(dev_id);
        job->m_dev_ip      = obj->get_dev_ip();
        job->m_ftp_folder  = obj->get_ftp_folder();
        job->m_access_code = obj->get_access_code();
        job->m_local_use_ssl_for_ftp = obj->local_use_ssl_for_ftp;
        job->m_local_use_ssl         = obj->local_use_ssl;
        job->connection_type  = obj->connection_type();
        job->cloud_print_only = obj->is_support_cloud_print_only;

        PrintPrepareData dados;
        dados.is_from_plater   = false;
        dados.plate_idx        = std::max(0, m_item.placa - 1);
        dados._3mf_path        = m_item.arquivo;
        dados._3mf_config_path = m_item.config.empty() ? m_item.arquivo : m_item.config;
        job->job_data = dados;
        PlateListData placas;
        placas.is_valid        = true;
        placas.plate_count     = std::max(1, m_item.placa);
        placas.cur_plate_index = std::max(0, m_item.placa - 1);
        placas.bed_type        = (BedType) m_item.mesa;
        job->plate_data   = placas;
        job->m_print_type = "from_normal";
        job->set_project_name(StudioMochilaPanel::nome_do_envio(m_item));

        // Mapa da AMS: uma posição por filamento do projeto (os que a placa não usa ficam -1 / 255)
        int maior = 0;
        for (const auto& f : m_item.filamentos) maior = std::max(maior, f.id);
        json v0 = json::array(), v1 = json::array();
        bool usa_ams = false;
        for (int i = 1; i <= maior; ++i) {
            int tray = -1;
            json item_v1 = {{"ams_id", 255}, {"slot_id", 255}};
            for (size_t k = 0; k < m_item.filamentos.size() && k < m_sel.size(); ++k) {
                if (m_item.filamentos[k].id != i) continue;
                const int s = m_sel[k];
                if (s < 0 || s >= (int) m_bandejas.size()) continue;
                const Bandeja& bj = m_bandejas[s];
                lembrar_rolo(dev_id, m_item.filamentos[k].tipo, m_item.filamentos[k].cor, bj.ams, bj.slot);
                if (bj.ams == VIRTUAL_TRAY_MAIN_ID) {
                    item_v1 = {{"ams_id", VIRTUAL_TRAY_MAIN_ID}, {"slot_id", 0}};
                } else {
                    tray    = bj.ams < 128 ? bj.ams * 4 + bj.slot : bj.ams;
                    item_v1 = {{"ams_id", bj.ams}, {"slot_id", bj.slot}};
                    usa_ams = true;
                }
            }
            v0.push_back(tray);
            v1.push_back(item_v1);
        }
        job->task_ams_mapping      = v0.dump();
        job->task_ams_mapping2     = v1.dump();
        job->task_ams_mapping_info = "";
        job->task_use_ams          = obj->HasAms() && usa_ams;

        job->sdcard_state = obj->GetStorage()->get_sdcard_state();
        job->has_sdcard   = wxGetApp().app_config->get("allow_abnormal_storage") == "true"
                                ? (job->sdcard_state == DevStorage::SdcardState::HAS_SDCARD_NORMAL ||
                                   job->sdcard_state == DevStorage::SdcardState::HAS_SDCARD_ABNORMAL)
                                : job->sdcard_state == DevStorage::SdcardState::HAS_SDCARD_NORMAL;
        job->could_emmc_print = obj->can_use_emmc_print();
        const bool nivelar = m_nivelar->GetValue(), fluxo = m_fluxo->GetValue();
        job->set_print_config(SelectMachineDialog::MachineBedTypeString.empty() ? std::string("auto") : SelectMachineDialog::MachineBedTypeString[0],
                              nivelar, fluxo, false, m_timelapse->GetValue(), true, false, nivelar ? 1 : 0, fluxo ? 1 : 0, 2);
        job->set_print_job_finished_event(EVT_STUDIO_FILA_ENVIADA, tx(m_item.id));
        const std::string id = m_item.id;
        job->on_check_ip_address_fail([id]() {
            wxGetApp().CallAfter([id]() {
                StudioMochilaPanel::marcar(id, "erro", "Não deu para falar com a impressora pela rede. Confira o IP e o código de acesso "
                                                       "na aba Dispositivo.");
            });
        });

        // Um trabalhador por envio: cada um avisa o seu item; ficam vivos até o Studio fechar.
        std::shared_ptr<ProgressIndicator> progresso = std::make_shared<StudioProgresso>(id);
        auto* trabalhador = new PlaterWorker<BoostThreadWorker>(plater, std::move(progresso), "studio_fila");
        queue_job(*trabalhador, job);

        auto itens = StudioMochilaPanel::ler();
        for (auto& x : itens)
            if (x.id == id) {
                x.situacao        = "mandando";
                x.erro.clear();
                x.terminou_em.clear();
                x.impressora_id   = dev_id;
                x.impressora_nome = nome_da_impressora(obj);
                x.mandado_em      = agora_na_tela();
            }
        StudioMochilaPanel::gravar(itens);
        vistos_imprimindo().erase(id);
        return "";
    }

private:
    // Impressora do portal (Fábrica): o arquivo da fila sobe ao portal como Imprimir agora naquela impressora. A ordem
    // avulsa entra no topo da Fila da Farm e a Farm manda quando ela estiver livre, com as cores da AMS dela.
    std::string mandar_pelo_portal(const std::string& serie)
    {
        boost::system::error_code ec;
        if (!fs::exists(m_item.arquivo, ec)) return "O arquivo desta placa não está mais na pasta da fila.";
        StudioMochilaPanel::mandar_ao_portal({m_item.id}, "estas", serie, [](bool ok, std::string msg) {
            if (!ok) MessageDialog(wxGetApp().mainframe, tx(msg), tx("Fila deste computador"), wxOK | wxICON_ERROR).ShowModal();
        });
        return "";
    }

    // Anycubic e as outras marcas: o G-code da placa sai do arquivo da fila e vai pela nuvem ou pela rede, num fio à parte.
    std::string mandar_marca(const std::string& chave)
    {
        std::string nome_imp = chave;
        bool ao_vivo = false;
        for (const auto& m : StudioMarcas::impressoras()) {
            if (m.chave != chave) continue;
            nome_imp = m.nome;
            ao_vivo  = m.ao_vivo;
            if (m.situacao == "desligada") return m.nome + " está desligada ou sem sinal.";
            if (m.situacao == "imprimindo" || m.situacao == "pausada") return m.nome + " está imprimindo agora.";
        }
        boost::system::error_code ec;
        if (!fs::exists(m_item.arquivo, ec)) return "O arquivo desta placa não está mais na pasta da fila.";
        auto itens = StudioMochilaPanel::ler();
        for (auto& x : itens)
            if (x.id == m_item.id) {
                x.situacao        = "mandando";
                x.erro.clear();
                x.terminou_em.clear();
                x.impressora_id   = chave;
                x.impressora_nome = nome_imp;
                x.mandado_em      = agora_na_tela();
            }
        StudioMochilaPanel::gravar(itens);
        vistos_imprimindo().erase(m_item.id);
        const std::string id = m_item.id, arquivo = m_item.arquivo, nome = m_item.nome;
        const int placa = m_item.placa, tempo = m_item.tempo_s;
        std::thread([=]() {
            std::string texto;
            const bool ok = StudioMarcas::mandar(chave, arquivo, placa, nome, texto);
            // 1.12.10: a marca que não diz a situação conta as horas pelo tempo previsto do arquivo
            if (ok && !ao_vivo) StudioHoras::somar(chave, tempo, 1);
            wxGetApp().CallAfter([=]() { StudioMochilaPanel::marcar(id, ok ? (ao_vivo ? "imprimindo" : "enviada") : "erro", ok ? "" : texto); });
        }).detach();
        return "";
    }

    // 1.12.11: ao escolher a impressora o Studio se conecta a ela (como o Imprimir placa) e pede o estado completo; as do
    // portal pedem o estado à Farm. Os rolos aparecem em poucos segundos; até lá o Mandar espera (no máximo ~10 s).
    void ler_rolos(bool de_novo)
    {
        if (m_vazio) { montar_cores(); return; }
        const std::string chave = escolhida();
        m_tentativas = 0;
        m_timer.Stop();
        const bool marca = chave.rfind("ANYC", 0) == 0 || chave.rfind("REDE", 0) == 0;
        if (marca) { montar_cores(); return; }
        const bool portal = chave.rfind("PORT:", 0) == 0;
        MachineObject* obj = impressora(portal ? chave.substr(5) : chave);
        if (!obj) { montar_cores(); return; }
        // 1.12.12: a impressora da conta Bambu que também está no portal pede os rolos aos dois ao mesmo tempo. A nuvem
        // da Bambu às vezes demora ou não manda o estado completo (Hugo viu a A201 parada em "Conectando..."); a Farm
        // já tem a AMS dela e responde em 1-2 s.
        const bool farm_tambem = obj->studio_tambem_no_portal && !obj->studio_codigo.empty();
        if (portal || farm_tambem)
            wxGetApp().studio_estado_da_farm(obj->get_dev_id());
        DeviceManager* dev = wxGetApp().getDeviceManager();
        if (dev && !portal && !(farm_tambem && !obj->is_online())) {
            if (de_novo && dev->get_selected_machine() != obj) dev->set_selected_machine(obj->get_dev_id());
            obj->command_request_push_all(true);
        }
        m_carregando = bandejas(obj).size() <= 1;
        montar_cores();
        m_timer.Start(1000);
    }

    void tique()
    {
        ++m_tentativas;
        const std::string chave = escolhida();
        const bool portal = chave.rfind("PORT:", 0) == 0;
        MachineObject* obj = impressora(portal ? chave.substr(5) : chave);
        if (!obj) { m_timer.Stop(); m_carregando = false; montar_cores(); return; }
        const bool farm_tambem = obj->studio_tambem_no_portal && !obj->studio_codigo.empty();
        if ((portal || farm_tambem) && m_tentativas % 3 == 0) wxGetApp().studio_estado_da_farm(obj->get_dev_id());
        if (!portal && m_tentativas == 6) obj->command_request_push_all(true);
        const size_t n = bandejas(obj).size();
        const bool pronto = n > 1 || m_tentativas >= 15 || (m_tentativas >= 4 && !obj->HasAms());
        if (pronto) {
            m_timer.Stop();
            m_carregando = false;
            montar_cores();
        } else if (n != m_ultimo_n) {
            montar_cores();
        }
        m_ultimo_n = n;
    }

    void montar_cores()
    {
        m_cores->Clear(true);
        if (m_popup && m_popup->IsShown()) m_popup->Dismiss();
        m_itens.clear();
        m_sel.clear();
        const std::string chave = escolhida();
        const bool portal = chave.rfind("PORT:", 0) == 0;
        const bool marca = chave.rfind("ANYC", 0) == 0 || chave.rfind("REDE", 0) == 0;
        m_nivelar->Show(!marca && !portal);
        m_timelapse->Show(!marca && !portal);
        m_fluxo->Show(!marca && !portal);
        m_atualizar->Show(!marca);
        m_rolos_msg->SetLabel(wxEmptyString);
        if (m_ok) m_ok->Enable(!m_vazio);
        if (m_vazio) { m_bandejas.clear(); m_titulo_cores->SetLabel(tx("Cores do arquivo")); Layout(); Fit(); return; }
        if (marca) {
            m_bandejas.clear();
            m_titulo_cores->SetLabel(tx("Cores do arquivo"));
            m_rolos_msg->SetLabel(tx(chave.rfind("ANYC", 0) == 0 ? "Cada cor vai para o slot da ACE de mesmo material e cor mais perto."
                                                                 : "Vai o filamento que está na impressora."));
            m_rolos_msg->SetForegroundColour(CINZA);
            m_rolos_msg->Wrap(FromDIP(640));
            Layout();
            Fit();
            return;
        }
        MachineObject* obj = impressora(portal ? chave.substr(5) : chave);
        m_bandejas = bandejas(obj);
        m_titulo_cores->SetLabel(tx(portal ? "Cores do arquivo" : obj && obj->HasAms() ? "Mapeamento de filamento AMS - clique no filamento para escolher o rolo"
                                                         : "Mapeamento de filamento - clique no filamento para escolher"));
        if (m_carregando) {
            m_rolos_msg->SetLabel(tx("Conectando a " + nome_da_impressora(obj) + " para ler os rolos..."));
            m_rolos_msg->SetForegroundColour(CINZA);
            if (m_ok && !portal) m_ok->Disable();
        }
        if (m_item.filamentos.empty()) {
            m_cores->Add(new wxStaticText(this, wxID_ANY, tx("Este arquivo não diz as cores: vai o que está na impressora.")));
        }
        std::set<int> usadas;
        std::string avisos;
        const std::string dev_id = obj ? obj->get_dev_id() : std::string();
        for (size_t k = 0; k < m_item.filamentos.size(); ++k) {
            const auto& f = m_item.filamentos[k];
            // A escolha: a lembrada desta impressora; senão o mesmo material e a cor mais perto (o externo por último)
            int melhor = (int) m_bandejas.size() - 1, nota = 1 << 30;
            int la = -1, ls = -1;
            const bool lembrou = rolo_lembrado(dev_id, f.tipo, f.cor, la, ls);
            bool tem_material = false;
            for (int i = 0; i < (int) m_bandejas.size(); ++i) {
                const Bandeja& bj = m_bandejas[i];
                if (maiusculas(bj.tipo) == maiusculas(f.tipo)) tem_material = true;
                if (lembrou && bj.ams == la && bj.slot == ls) { melhor = i; nota = -1; break; }
                if (bj.ams == VIRTUAL_TRAY_MAIN_ID && bj.cor.empty()) continue;
                int n = (maiusculas(bj.tipo) == maiusculas(f.tipo) ? 0 : 1000) + distancia(bj.cor, f.cor) + (usadas.count(i) ? 400 : 0);
                if (n < nota) { nota = n; melhor = i; }
            }
            usadas.insert(melhor);
            m_sel.push_back(melhor);
            auto* it = new MaterialItem(this, cor_wx(f.cor), tx(f.tipo));
            m_itens.push_back(it);
            mostrar_rolo(k);
            if (!portal) {
                it->SetCursor(wxCursor(wxCURSOR_HAND));
                it->Bind(wxEVT_LEFT_UP, [this, k](wxMouseEvent&) { CallAfter([this, k]() { abrir_rolos(k); }); });
            }
            m_cores->Add(it, 0);
            if (!tem_material && !m_carregando && !f.tipo.empty())
                avisos += "Nenhum rolo de " + f.tipo + " nesta impressora: ponha um ou escolha outro rolo ou impressora.\n";
        }
        Layout();
        Fit();
        if (portal) {
            m_rolos_msg->SetLabel(tx(m_carregando ? "Lendo os rolos pela Farm..."
                                                  : "Vai pelo portal, como Imprimir agora nesta impressora: entra no topo da Fila da Farm, "
                                                    "e a Farm liga cada cor ao rolo dela sozinha."));
            m_rolos_msg->SetForegroundColour(CINZA);
            m_rolos_msg->Wrap(FromDIP(640));
            Layout();
            Fit();
            return;
        }
        // 1.12.12: passou o tempo e a AMS não mandou os rolos: dizer, em vez de ficar só o carretel externo sem explicação
        if (!m_carregando && obj && obj->HasAms() && m_bandejas.size() <= 1)
            avisos = "A " + nome_da_impressora(obj) + " não mandou os rolos da AMS. Confira se ela está ligada e toque em "
                     "Atualizar os rolos.\n" + avisos;
        if (!m_carregando) conferir_rolos(avisos);
    }

    // O que avisar com os rolos escolhidos: material diferente e rolo que não dá para a peça
    void conferir_rolos(const std::string& extra = "")
    {
        std::string ok, alerta = extra;
        for (size_t k = 0; k < m_item.filamentos.size() && k < m_sel.size(); ++k) {
            const int s = m_sel[k];
            if (s < 0 || s >= (int) m_bandejas.size()) continue;
            const auto& f = m_item.filamentos[k];
            const Bandeja& bj = m_bandejas[s];
            // 1.12.12: o quadradinho do filamento com aviso fica marcado, como no Imprimir placa
            if (k < m_itens.size()) {
                const bool ruim = (!bj.tipo.empty() && !f.tipo.empty() && maiusculas(bj.tipo) != maiusculas(f.tipo)) ||
                                  (bj.sobra_g() > 0 && f.gramas > 0 && bj.sobra_g() < f.gramas);
                if (ruim) m_itens[k]->on_warning(); else m_itens[k]->on_normal();
            }
            if (!bj.tipo.empty() && !f.tipo.empty() && maiusculas(bj.tipo) != maiusculas(f.tipo))
                alerta += "Rolo " + bj.letra() + " é " + bj.tipo + " e a cor " + std::to_string(f.id) + " pede " + f.tipo + ".\n";
            if (bj.sobra_g() > 0 && f.gramas > 0 && bj.sobra_g() < f.gramas)
                alerta += "O rolo " + bj.letra() + " tem ~" + std::to_string(bj.sobra_g()) + " g e a peça pede " + gramas_na_tela(f.gramas) +
                          ": pode acabar no meio.\n";
            else if (ok.empty() && !bj.tipo.empty())
                ok = "Rolo " + bj.letra() + " - " + bj.tipo + (bj.sobra_g() > 0 ? " (sobra ~" + std::to_string(bj.sobra_g()) + " g)" : "") +
                     ". Clique no filamento para trocar o rolo.";
        }
        if (!alerta.empty()) {
            m_rolos_msg->SetLabel(tx(alerta.substr(0, alerta.size() - 1)));
            m_rolos_msg->SetForegroundColour(wxColour(200, 60, 20));
        } else {
            m_rolos_msg->SetLabel(tx(ok.empty() ? "" : "✓ " + ok));
            m_rolos_msg->SetForegroundColour(VERDE);
        }
        m_rolos_msg->Wrap(FromDIP(640));
        if (m_ok) m_ok->Enable(true);
        Layout();
        Fit();
    }

    StudioMochilaPanel::Item  m_item;
    std::vector<std::string>  m_ids;
    std::vector<Bandeja>      m_bandejas;
    std::vector<int>          m_sel;      // por cor do arquivo: o índice em m_bandejas
    struct Opcao {
        std::string chave, rotulo, nome, origem;   // origem: portal, bambu, rede, anycubic
        bool        livre{false};
    };
    std::vector<Opcao>        m_todas;
    std::string               m_origem;   // "" = Todas
    wxBoxSizer*               m_seg{nullptr};
    wxCheckBox*               m_livres{nullptr};
    std::vector<MaterialItem*> m_itens;   // um quadradinho do Orca por filamento do arquivo
    AmsMapingPopup*           m_popup{nullptr};
    StudioEscolha*                 m_lista{nullptr};
    wxStaticText*             m_atualizar{nullptr};
    wxStaticText*             m_rolos_msg{nullptr};
    wxTimer                   m_timer;
    int                       m_tentativas{0};
    size_t                    m_ultimo_n{0};
    bool                      m_carregando{false};
    bool                      m_vazio{false};
    wxStaticText*             m_fora{nullptr};
    wxStaticText*             m_titulo_cores{nullptr};
    wxFlexGridSizer*          m_cores{nullptr};
    wxCheckBox*               m_nivelar{nullptr};
    wxCheckBox*               m_timelapse{nullptr};
    wxCheckBox*               m_fluxo{nullptr};
    wxButton*                 m_ok{nullptr};
};

// Liga o clique em todo o cartão (o painel e o que está dentro dele, menos os botões).
void clique_no_cartao(wxWindow* w, std::function<void()> faz)
{
    if (!w) return;
    if (!dynamic_cast<wxButton*>(w))
        w->Bind(wxEVT_LEFT_UP, [faz](wxMouseEvent& e) { faz(); e.Skip(); });
    for (wxWindow* f : w->GetChildren()) clique_no_cartao(f, faz);
}

wxBitmap miniatura(const std::string& png, int lado)
{
    wxImage img;
    if (!png.empty() && img.LoadFile(tx(png), wxBITMAP_TYPE_PNG)) {
        img.Rescale(lado, lado, wxIMAGE_QUALITY_HIGH);
        return wxBitmap(img);
    }
    wxImage vazio(lado, lado);
    vazio.SetRGB(wxRect(0, 0, lado, lado), 235, 235, 235);
    return wxBitmap(vazio);
}

} // namespace

// ---- A aba ----

StudioMochilaPanel::StudioMochilaPanel(wxWindow* parent)
    : wxScrolledWindow(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxVSCROLL)
{
    aba_aberta() = this;
    SetScrollRate(0, FromDIP(16));
    const int borda = FromDIP(14);
    auto* principal = new wxBoxSizer(wxVERTICAL);

    auto* titulo = new wxStaticText(this, wxID_ANY, tx("Mochila de Nerd 3D"));
    titulo->SetFont(titulo->GetFont().Bold().Scaled(1.6f));
    titulo->SetForegroundColour(LARANJA);
    principal->Add(titulo, 0, wxLEFT | wxRIGHT | wxTOP, borda);
    auto* sub = new wxStaticText(this, wxID_ANY, tx("Tudo aqui fica neste computador e não precisa da Fábrica: a fila, as impressoras e as contas."));
    sub->SetForegroundColour(CINZA);
    principal->Add(sub, 0, wxLEFT | wxRIGHT | wxTOP, borda / 2);

    // 1.12.09 (Hugo, 18/12/2026: "deixe essas abas maiores, e a selecionada fica laranja"): no lugar das abas do
    // sistema, botões grandes e um livro sem orelhas; a escolhida fica laranja.
    auto* barra = new wxBoxSizer(wxHORIZONTAL);
    m_abas = new wxSimplebook(this, wxID_ANY);
    m_abas->AddPage(montar_fila(m_abas), tx("Fila deste computador"), true);
    m_abas->AddPage(montar_contas(m_abas), tx("Conexões"));
    m_abas->AddPage(montar_versao(m_abas), tx("Versão e ajuda"));
    // 1.12.16: os pedidos para a Mochila de Nerd imprimir (no fim, para Conexões continuar a 2ª: abrir_conexoes)
    m_abas->AddPage(new StudioPedidosMN(m_abas), tx("Pedidos na Mochila de Nerd"));
    const char* nomes[] = {"Fila deste computador", "Conexões", "Versão e ajuda", "Pedidos na Mochila de Nerd"};
    for (int i = 0; i < 4; ++i) {
        auto* aba = new wxPanel(this, wxID_ANY);
        auto* rot = new wxStaticText(aba, wxID_ANY, tx(nomes[i]));
        rot->SetFont(rot->GetFont().Bold().Scaled(1.2f));
        auto* s = new wxBoxSizer(wxHORIZONTAL);
        s->Add(rot, 0, wxALL, FromDIP(12));
        aba->SetSizer(s);
        aba->SetCursor(wxCursor(wxCURSOR_HAND));
        auto clique = [this, i](wxMouseEvent&) { escolher_aba(i); };
        aba->Bind(wxEVT_LEFT_UP, clique);
        rot->Bind(wxEVT_LEFT_UP, clique);
        barra->Add(aba, 0, wxRIGHT, FromDIP(6));
        m_botoes_aba.push_back(aba);
    }
    // 1.12.20: ⟳ Atualizar na mesma linha das abas, à direita, com a hora da última busca
    barra->AddStretchSpacer();
    m_atualizado = new wxStaticText(this, wxID_ANY, wxEmptyString);
    m_atualizado->SetForegroundColour(CINZA);
    barra->Add(m_atualizado, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(10));
    m_bt_atualizar = new wxButton(this, wxID_ANY, tx("⟳ Atualizar"));
    m_bt_atualizar->SetToolTip(tx("Busca de novo o que está nesta aba (também F5). Ela se atualiza sozinha a cada minuto."));
    m_bt_atualizar->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { atualizar_aba_aberta(); });
    barra->Add(m_bt_atualizar, 0, wxALIGN_CENTER_VERTICAL);
    principal->Add(barra, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, borda);
    auto* linha_aba = new wxPanel(this, wxID_ANY, wxDefaultPosition, wxSize(-1, FromDIP(3)));
    linha_aba->SetBackgroundColour(LARANJA);
    principal->Add(linha_aba, 0, wxEXPAND | wxLEFT | wxRIGHT, borda);
    // 1.12.11: a página mais larga (textos compridos da Versão e ajuda) fazia o livro inteiro passar da janela e os botões da
    // direita (Ver impressoras, ⋯, + Nova conexão) ficavam fora da tela. Com a largura mínima pequena, cada aba usa a da janela.
    m_abas->SetMinSize(wxSize(FromDIP(600), -1));
    for (size_t k = 0; k < m_abas->GetPageCount(); ++k) m_abas->GetPage(k)->SetMinSize(wxSize(FromDIP(600), -1));
    sub->Wrap(FromDIP(900));
    principal->Add(m_abas, 1, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, borda);
    escolher_aba(0);
    SetSizer(principal);

    m_vigia = new wxTimer(this);
    Bind(wxEVT_TIMER, [this](wxTimerEvent&) {
        // 1.12.10: de minuto em minuto mesmo com a aba fechada, para contar as horas das marcas sem contador
        static int voltas = 0;
        bool precisa = IsShownOnScreen() || (m_aviso_livre && m_aviso_livre->GetValue()) || (++voltas % 6 == 0);
        for (const auto& it : m_itens)
            if (eh_marca(it.impressora_id) && (it.situacao == "imprimindo" || it.situacao == "mandando")) precisa = true;
        if (precisa) StudioMarcas::atualizar_em_segundo_plano();
        vigiar();
    }, m_vigia->GetId());
    StudioMarcas::quando_mudar([]() { StudioMochilaPanel::avisar(); });
    StudioMarcas::atualizar_em_segundo_plano();
    m_vigia->Start(10000);
    m_vivo = new wxTimer(this);
    Bind(wxEVT_TIMER, [this](wxTimerEvent&) {
        if (!IsShownOnScreen()) return;
        atualizar_linhas();
        mostrar_detalhes();
    }, m_vivo->GetId());
    m_vivo->Start(3000);

    Bind(wxEVT_SHOW, [this](wxShowEvent& e) {
        if (e.IsShown()) atualizar();
        e.Skip();
    });
    m_minuto = new wxTimer(this);
    Bind(wxEVT_TIMER, [this](wxTimerEvent&) { if (IsShownOnScreen()) atualizar_aba_aberta(); }, m_minuto->GetId());
    m_minuto->Start(60000);
    Bind(wxEVT_CHAR_HOOK, [this](wxKeyEvent& e) {
        if (e.GetKeyCode() == WXK_F5 && IsShownOnScreen()) { atualizar_aba_aberta(); return; }
        e.Skip();
    });
    ligar_o_aviso_do_envio();
    atualizar();
    studio_tema_vivo(this);   // 1.12.23: tema escuro
}

void StudioMochilaPanel::atualizar_aba_aberta()
{
    if (m_atualizando || !m_abas || !m_bt_atualizar) return;
    m_atualizando = true;
    m_bt_atualizar->SetLabel(tx("⟳ Atualizando..."));
    m_bt_atualizar->Enable(false);
    wxWeakRef<StudioMochilaPanel> eu(this);
    auto terminou = [eu]() {
        if (!eu) return;
        eu->m_atualizando = false;
        eu->m_bt_atualizar->SetLabel(tx("⟳ Atualizar"));
        eu->m_bt_atualizar->Enable(true);
        const std::time_t t = std::time(nullptr);
        char h[16];
        std::strftime(h, sizeof(h), "%H:%M", std::localtime(&t));
        eu->m_atualizado->SetLabel(tx(std::string("atualizado às ") + h));
        eu->Layout();
    };
    const int i = m_abas->GetSelection();
    if (i < 0) { terminou(); return; }
    if (auto* pedidos = dynamic_cast<StudioPedidosMN*>(m_abas->GetPage(i))) {
        pedidos->recarregar(terminou);
        return;
    }
    if (i == 0) {   // a fila: as impressoras das marcas e a Fila da Farm também
        StudioMarcas::atualizar_em_segundo_plano();
        m_farm_quando = 0;
        consultar_farm();
    }
    atualizar();
    wxGetApp().CallAfter(terminou);
}

void StudioMochilaPanel::abrir_conexoes()
{
    if (MainFrame* mf = wxGetApp().mainframe)
        mf->select_tab(wxString(TAB_ID_MOCHILA));
    if (StudioMochilaPanel* p = aba_aberta().get())
        p->escolher_aba(1);
}

// 1.12.16: abre a aba Mochila de Nerd 3D já em Pedidos na Mochila de Nerd, mostrando este pedido
void StudioMochilaPanel::abrir_pedidos(int pedido)
{
    if (MainFrame* mf = wxGetApp().mainframe)
        mf->select_tab(wxString(TAB_ID_MOCHILA));
    StudioPedidosMN::avisar_que_mudou(pedido);
    if (StudioMochilaPanel* p = aba_aberta().get())
        p->escolher_aba(3);
}

void StudioMochilaPanel::escolher_aba(int i)
{
    if (!m_abas || i < 0 || i >= (int) m_botoes_aba.size()) return;
    m_abas->SetSelection(i);
    for (int k = 0; k < (int) m_botoes_aba.size(); ++k) {
        wxPanel* aba = m_botoes_aba[k];
        const bool sel = k == i;
        aba->SetBackgroundColour(sel ? LARANJA : wxColour(233, 235, 238));
        for (wxWindow* f : aba->GetChildren()) {
            f->SetForegroundColour(sel ? *wxWHITE : wxColour(60, 60, 60));
            f->SetBackgroundColour(aba->GetBackgroundColour());
        }
        aba->Refresh();
    }
    Layout();
}

StudioMochilaPanel::~StudioMochilaPanel()
{
    if (m_vigia) m_vigia->Stop();
    if (m_vivo) m_vivo->Stop();
}

wxWindow* StudioMochilaPanel::montar_fila(wxWindow* pai)
{
    auto* p = new wxPanel(pai);
    const int b = FromDIP(10);
    auto* raiz = new wxBoxSizer(wxVERTICAL);

    m_resumo = new wxStaticText(p, wxID_ANY, wxEmptyString);
    raiz->Add(m_resumo, 0, wxLEFT | wxRIGHT | wxTOP, b);
    auto* dica = new wxStaticText(p, wxID_ANY, tx("Toque numa linha para ver os detalhes ao lado. Mandar envia o arquivo já fatiado, "
                                                   "sem voltar para a Preparação."));
    dica->SetForegroundColour(CINZA);
    raiz->Add(dica, 0, wxLEFT | wxRIGHT | wxTOP, FromDIP(4));

    auto* colunas = new wxBoxSizer(wxHORIZONTAL);
    // Esquerda: os cartões
    auto* esq = new wxBoxSizer(wxVERTICAL);
    m_lista = new wxScrolledWindow(p, wxID_ANY, wxDefaultPosition, wxSize(FromDIP(560), FromDIP(420)), wxVSCROLL | wxBORDER_THEME);
    m_lista->SetScrollRate(0, FromDIP(12));
    m_lista_sizer = new wxBoxSizer(wxVERTICAL);
    m_lista->SetSizer(m_lista_sizer);
    esq->Add(m_lista, 1, wxEXPAND);

    auto* botoes = new wxBoxSizer(wxHORIZONTAL);
    auto botao = [p, botoes, this](const char* t, std::function<void()> faz) {
        auto* bt = new wxButton(p, wxID_ANY, tx(t));
        bt->Bind(wxEVT_BUTTON, [faz](wxCommandEvent&) { faz(); });
        botoes->Add(bt, 0, wxRIGHT, FromDIP(6));
        return bt;
    };
    botao("+ Pôr arquivo", [this]() { por_arquivo(); })->SetToolTip(tx("Põe na fila um .gcode.3mf já fatiado (do Studio, do Bambu Studio ou do Orca)."));
    botao("Subir", [this]() { mover(-1); });
    botao("Descer", [this]() { mover(1); });
    botao("Tirar da fila", [this]() { tirar(); });
    botao("Limpar as mandadas", [this]() { limpar_mandadas(); });
    esq->Add(botoes, 0, wxTOP, FromDIP(8));

    auto* l_aviso = new wxBoxSizer(wxHORIZONTAL);
    m_aviso_livre = new wxCheckBox(p, wxID_ANY, tx("Avisar quando esta impressora terminar e oferecer a próxima:"));
    m_aviso_livre->SetToolTip(tx("O Studio não manda sozinho: a peça que acabou está na mesa. Ele avisa, você tira a peça "
                                 "e toca em Mandar a próxima."));
    m_imp_aviso = new StudioEscolha(p, wxID_ANY);
    l_aviso->Add(m_aviso_livre, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
    l_aviso->Add(m_imp_aviso, 1, wxALIGN_CENTER_VERTICAL);
    esq->Add(l_aviso, 0, wxEXPAND | wxTOP, FromDIP(8));
    if (AppConfig* cfg = wxGetApp().app_config)
        m_aviso_livre->SetValue(cfg->get("studio_fila_avisar") == "1");
    m_aviso_livre->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent&) {
        if (AppConfig* cfg = wxGetApp().app_config) {
            cfg->set("studio_fila_avisar", m_aviso_livre->GetValue() ? "1" : "0");
            cfg->save();
        }
        m_estava_imprimindo = false;
    });
    m_imp_aviso->Bind(wxEVT_CHOICE, [this](wxCommandEvent&) {
        const int s = m_imp_aviso->GetSelection();
        if (AppConfig* cfg = wxGetApp().app_config) {
            cfg->set("studio_fila_impressora", s > 0 && s < (int) m_imp_ids.size() ? m_imp_ids[s] : "");
            cfg->save();
        }
        m_estava_imprimindo = false;
    });
    colunas->Add(esq, 3, wxEXPAND | wxRIGHT, b);

    // Direita: os detalhes da linha tocada
    m_det = new wxPanel(p, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_THEME);
    auto* d = new wxBoxSizer(wxVERTICAL);
    m_det_titulo = new wxStaticText(m_det, wxID_ANY, tx("Detalhes"));
    m_det_titulo->SetFont(m_det_titulo->GetFont().Bold().Scaled(1.15f));
    d->Add(m_det_titulo, 0, wxALL, b);
    auto* d_meio = new wxBoxSizer(wxHORIZONTAL);
    m_det_foto = new wxStaticBitmap(m_det, wxID_ANY, miniatura("", FromDIP(150)));
    d_meio->Add(m_det_foto, 0, wxRIGHT, b);
    auto* d_txt = new wxBoxSizer(wxVERTICAL);
    m_det_situacao = new wxStaticText(m_det, wxID_ANY, wxEmptyString);
    m_det_situacao->SetFont(m_det_situacao->GetFont().Bold().Scaled(1.3f));
    d_txt->Add(m_det_situacao, 0, wxBOTTOM, FromDIP(6));
    m_det_barra = new wxGauge(m_det, wxID_ANY, 100, wxDefaultPosition, wxSize(-1, FromDIP(8)));
    d_txt->Add(m_det_barra, 0, wxEXPAND | wxBOTTOM, FromDIP(6));
    m_det_vivo = new wxStaticText(m_det, wxID_ANY, wxEmptyString);
    d_txt->Add(m_det_vivo, 0, wxEXPAND);
    d_meio->Add(d_txt, 1, wxEXPAND);
    d->Add(d_meio, 0, wxEXPAND | wxLEFT | wxRIGHT, b);
    m_det_info = new wxStaticText(m_det, wxID_ANY, tx("Toque numa linha da fila."));
    d->Add(m_det_info, 0, wxEXPAND | wxALL, b);
    auto* d_bt = new wxBoxSizer(wxHORIZONTAL);
    m_det_mandar = new wxButton(m_det, wxID_ANY, tx("Mandar para a impressora"));
    m_det_mandar->SetBackgroundColour(LARANJA);
    m_det_mandar->SetForegroundColour(*wxWHITE);
    m_det_mandar->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { mandar(m_escolhido); });
    m_det_pausar = new wxButton(m_det, wxID_ANY, tx("Pausar"));
    m_det_pausar->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        const int i = posicao(m_escolhido);
        if (i < 0) return;
        StudioMarcas::Impressora mc;
        if (marca_da_chave(m_itens[i].impressora_id, mc)) {
            const std::string chave = mc.chave, acao = mc.situacao == "pausada" ? "continuar" : "pausar";
            std::thread([chave, acao]() {
                std::string texto;
                if (!StudioMarcas::comando(chave, acao, texto))
                    wxGetApp().CallAfter([texto]() { MessageDialog(wxGetApp().mainframe, tx(texto), tx("Impressora"), wxOK).ShowModal(); });
            }).detach();
            return;
        }
        MachineObject* obj = impressora(m_itens[i].impressora_id);
        if (!obj) return;
        if (obj->is_in_printing_pause()) obj->command_task_resume();
        else obj->command_task_pause();
    });
    m_det_parar = new wxButton(m_det, wxID_ANY, tx("Parar"));
    m_det_parar->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        const int i = posicao(m_escolhido);
        if (i < 0) return;
        StudioMarcas::Impressora mc;
        if (marca_da_chave(m_itens[i].impressora_id, mc)) {
            MessageDialog dlg(this, tx("Parar a impressão em " + mc.nome + "? Ela não volta de onde parou."), tx("Parar a impressão"),
                              wxYES_NO | wxICON_WARNING);
            dlg.SetButtonLabel(wxID_YES, tx("Parar"));
            dlg.SetButtonLabel(wxID_NO, tx("Continuar imprimindo"));
            if (dlg.ShowModal() != wxID_YES) return;
            const std::string chave = mc.chave;
            std::thread([chave]() {
                std::string texto;
                if (!StudioMarcas::comando(chave, "parar", texto))
                    wxGetApp().CallAfter([texto]() { MessageDialog(wxGetApp().mainframe, tx(texto), tx("Impressora"), wxOK).ShowModal(); });
            }).detach();
            return;
        }
        MachineObject* obj = impressora(m_itens[i].impressora_id);
        if (!obj) return;
        MessageDialog dlg(this, tx("Parar a impressão em " + nome_da_impressora(obj) + "? Ela não volta de onde parou."),
                          tx("Parar a impressão"), wxYES_NO | wxICON_WARNING);
        dlg.SetButtonLabel(wxID_YES, tx("Parar"));
        dlg.SetButtonLabel(wxID_NO, tx("Continuar imprimindo"));
        if (dlg.ShowModal() == wxID_YES) obj->command_task_abort();
    });
    m_det_dispositivo = new wxButton(m_det, wxID_ANY, tx("Abrir no Dispositivo"));
    m_det_dispositivo->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        const int i = posicao(m_escolhido);
        if (i < 0 || m_itens[i].impressora_id.empty()) return;
        if (DeviceManager* dev = wxGetApp().getDeviceManager()) dev->set_selected_machine(m_itens[i].impressora_id);
        if (wxGetApp().mainframe) wxGetApp().mainframe->select_tab(wxString(TAB_ID_MONITOR));
    });
    // 1.12.26: depois do -26 da Bambu, um toque abre o Mandar já com esta impressora pelo portal (Fila da Farm)
    m_det_portal = new wxButton(m_det, wxID_ANY, tx("Mandar pelo portal"));
    m_det_portal->SetBackgroundColour(LARANJA);
    m_det_portal->SetForegroundColour(*wxWHITE);
    m_det_portal->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        const int i = posicao(m_escolhido);
        if (i < 0) return;
        mandar(m_escolhido, "PORT:" + m_itens[i].impressora_id);
    });
    m_det_portal->Hide();
    d_bt->Add(m_det_portal, 0, wxRIGHT, FromDIP(6));
    d_bt->Add(m_det_mandar, 0, wxRIGHT, FromDIP(6));
    d_bt->Add(m_det_pausar, 0, wxRIGHT, FromDIP(6));
    d_bt->Add(m_det_parar, 0, wxRIGHT, FromDIP(6));
    d_bt->Add(m_det_dispositivo, 0);
    d->Add(d_bt, 0, wxALL, b);
    m_det->SetSizer(d);
    colunas->Add(m_det, 2, wxEXPAND);

    raiz->Add(colunas, 1, wxEXPAND | wxALL, b);
    p->SetSizer(raiz);
    return p;
}

// ---- 1.12.09 (Hugo, 18/12/2026): Conexões e Versão e ajuda ------------------------------------------------------
// "Melhor ter apenas as conexões, adicionar nova conexão e em cada conexão um botão Ver impressoras, que abre um modal."
// Cada conexão é um cartão (portal, cada conta Bambu, cada conta Anycubic, cada impressora de outra marca); o ⋯ traz o
// que se faz com ela e o "+ Nova conexão" junta todos os jeitos de ligar.

namespace {

struct LinhaImp { std::string nome, modelo, situacao, horas, chave; };

struct Conexao {
    std::string sigla;
    wxColour    cor;
    std::string nome, sub, estado;
    wxColour    estado_cor;
    std::string qtd;
    std::vector<LinhaImp> imps;
    std::vector<std::pair<std::string, std::function<void()>>> menu;
};

// Um painel branco com borda fina: o cartão das telas novas.
wxPanel* cartao(wxWindow* pai)
{
    auto* c = new wxPanel(pai, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_SIMPLE);
    c->SetBackgroundColour(*wxWHITE);
    return c;
}

wxButton* botao_laranja(wxWindow* pai, const std::string& t)
{
    auto* b = new wxButton(pai, wxID_ANY, tx(t));
    b->SetBackgroundColour(LARANJA);
    b->SetForegroundColour(*wxWHITE);
    return b;
}

void ver_impressoras(wxWindow* pai, const Conexao& c)
{
    wxDialog dlg(pai, wxID_ANY, tx("Impressoras - " + c.nome), wxDefaultPosition, wxDefaultSize, wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER);
    auto* raiz = new wxBoxSizer(wxVERTICAL);
    auto* lista = new wxListCtrl(&dlg, wxID_ANY, wxDefaultPosition, wxSize(dlg.FromDIP(820), dlg.FromDIP(420)), wxLC_REPORT | wxLC_SINGLE_SEL);
    // 1.12.10 (Hugo, 18/12/2026): a caixa "Mostrar" de cada impressora. Desmarcada, ela sai da aba Dispositivo, do Imprimir
    // placa e das listas de envio deste computador; continua aqui para voltar.
    lista->EnableCheckBoxes(true);
    lista->InsertColumn(0, tx("Mostrar / Impressora"), wxLIST_FORMAT_LEFT, dlg.FromDIP(330));
    lista->InsertColumn(1, tx("Modelo"), wxLIST_FORMAT_LEFT, dlg.FromDIP(150));
    lista->InsertColumn(2, tx("Situação"), wxLIST_FORMAT_LEFT, dlg.FromDIP(130));
    lista->InsertColumn(3, tx("Horas impressas"), wxLIST_FORMAT_LEFT, dlg.FromDIP(150));
    // 1.12.11: as bolinhas dos rolos carregados, para ver de longe qual impressora está com qual cor
    lista->InsertColumn(4, tx("Rolos"), wxLIST_FORMAT_LEFT, dlg.FromDIP(230));
    const int lado = dlg.FromDIP(14), larg = lado * 5 + dlg.FromDIP(8);
    auto* imagens = new wxImageList(larg, lado, false);
    lista->AssignImageList(imagens, wxIMAGE_LIST_SMALL);
    long n = 0;
    std::vector<std::string> chaves;
    for (const auto& i : c.imps) {
        lista->InsertItem(n, tx(i.nome), -1);
        lista->CheckItem(n, !StudioHoras::oculta(i.chave));
        chaves.push_back(i.chave);
        lista->SetItem(n, 1, tx(i.modelo));
        lista->SetItem(n, 2, tx(i.situacao));
        lista->SetItem(n, 3, tx(i.horas));
        if (MachineObject* o = eh_marca(i.chave) ? nullptr : impressora(i.chave)) {
            if (o->studio_do_portal || (o->studio_tambem_no_portal && !o->is_online())) wxGetApp().studio_estado_da_farm(o->get_dev_id());
            std::vector<Bandeja> rs = bandejas(o);
            std::string tipos;
            wxBitmap bmp(larg, lado);
            {
                wxMemoryDC dc(bmp);
                dc.SetBackground(*wxWHITE_BRUSH);
                dc.Clear();
                int x = 0;
                for (const auto& r : rs) {
                    if (r.ams == VIRTUAL_TRAY_MAIN_ID && r.cor.empty()) continue;
                    if (x + lado > larg) break;
                    dc.SetPen(wxPen(wxColour(180, 180, 180), 1));
                    dc.SetBrush(wxBrush(r.cor.empty() ? wxColour(238, 238, 238) : cor_wx(r.cor)));
                    dc.DrawCircle(x + lado / 2, lado / 2, lado / 2 - 1);
                    x += lado + 2;
                    tipos += (tipos.empty() ? "" : " ") + r.letra();
                }
                dc.SelectObject(wxNullBitmap);
            }
            if (!tipos.empty()) {
                const int idx = imagens->Add(bmp);
                lista->SetItem(n, 4, tx(tipos));
                lista->SetItemColumnImage(n, 4, idx);
            } else {
                lista->SetItem(n, 4, tx(o->is_online() ? "sem leitura (abra no Dispositivo)" : "-"));
            }
        }
        const std::string s = i.situacao;
        if (s.rfind("Desligada", 0) == 0 || s == "desligada") lista->SetItemTextColour(n, VERMELHO);
        else if (s.find("mprimindo") != std::string::npos) lista->SetItemTextColour(n, LARANJA);
        ++n;
    }
    int livres = 0;
    for (const auto& i : c.imps)
        if (i.situacao == "Livre" || i.situacao == "livre") ++livres;
    auto* topo = new wxStaticText(&dlg, wxID_ANY, tx(std::to_string(c.imps.size()) + (c.imps.size() == 1 ? " impressora" : " impressoras") +
                                                     " - " + std::to_string(livres) + (livres == 1 ? " livre" : " livres")));
    topo->SetForegroundColour(CINZA);
    raiz->Add(topo, 0, wxALL, dlg.FromDIP(14));
    if (c.imps.empty()) {
        auto* v = new wxStaticText(&dlg, wxID_ANY, tx(c.qtd.empty() ? "Nenhuma impressora nesta conexão." : c.qtd));
        raiz->Add(v, 0, wxLEFT | wxRIGHT | wxBOTTOM, dlg.FromDIP(14));
    }
    auto marcar = [chaves](wxListEvent& e, bool mostrar) {
        const long k = e.GetIndex();
        if (k >= 0 && k < (long) chaves.size()) StudioHoras::ocultar(chaves[k], !mostrar);
    };
    lista->Bind(wxEVT_LIST_ITEM_CHECKED, [marcar](wxListEvent& e) { marcar(e, true); });
    lista->Bind(wxEVT_LIST_ITEM_UNCHECKED, [marcar](wxListEvent& e) { marcar(e, false); });
    raiz->Add(lista, 1, wxEXPAND | wxLEFT | wxRIGHT, dlg.FromDIP(14));
    auto* dica = new wxStaticText(&dlg, wxID_ANY, tx("Desmarque Mostrar para esconder uma impressora que você não usa: ela sai da aba Dispositivo, "
                                                      "do Imprimir placa e das listas de envio deste computador. Escolha uma do "
                                                      "portal e toque em Câmeras e comandos (ou dê dois cliques nela)."));
    dica->SetForegroundColour(CINZA);
    dica->Wrap(dlg.FromDIP(800));
    raiz->Add(dica, 0, wxLEFT | wxRIGHT | wxTOP, dlg.FromDIP(14));
    raiz->Add(new wxStaticLine(&dlg), 0, wxEXPAND | wxALL, dlg.FromDIP(14));
    // 1.12.13 (Hugo, 20/12/2026: "vamos deixar tudo junto"): o Câmeras e comandos saiu do Dispositivo e vem para cá.
    // Abre a impressora escolhida na Fila da Farm (câmeras, pausar, parar, luz); só serve às que vêm do portal.
    auto* rodape = new wxBoxSizer(wxHORIZONTAL);
    auto* fechar = new wxButton(&dlg, wxID_OK, tx("Fechar"));
    auto* cameras = botao_laranja(&dlg, "Câmeras e comandos");
    cameras->SetToolTip(tx("Abre a impressora escolhida na Fila da Farm: câmeras, pausar, continuar, parar e luz. "
                           "Só para as impressoras do portal."));
    cameras->Disable();
    auto do_portal = [chaves](long k) -> MachineObject* {
        if (k < 0 || k >= (long) chaves.size() || eh_marca(chaves[k])) return nullptr;
        MachineObject* o = impressora(chaves[k]);
        return o && !o->studio_codigo.empty() ? o : nullptr;
    };
    auto abrir = [do_portal](long k) {
        if (MachineObject* o = do_portal(k)) wxGetApp().studio_abrir_cameras(o->get_dev_id(), o->studio_camera_url);
    };
    lista->Bind(wxEVT_LIST_ITEM_SELECTED, [cameras, do_portal](wxListEvent& e) { cameras->Enable(do_portal(e.GetIndex()) != nullptr); });
    lista->Bind(wxEVT_LIST_ITEM_DESELECTED, [cameras](wxListEvent&) { cameras->Disable(); });
    lista->Bind(wxEVT_LIST_ITEM_ACTIVATED, [abrir](wxListEvent& e) { abrir(e.GetIndex()); });
    cameras->Bind(wxEVT_BUTTON, [lista, abrir](wxCommandEvent&) {
        abrir(lista->GetNextItem(-1, wxLIST_NEXT_ALL, wxLIST_STATE_SELECTED));
    });
    rodape->Add(fechar, 0, wxRIGHT, dlg.FromDIP(8));
    rodape->Add(cameras, 0);
    raiz->Add(rodape, 0, wxLEFT | wxBOTTOM, dlg.FromDIP(14));
    dlg.SetSizerAndFit(raiz);
    dlg.CentreOnParent();
    studio_tema_vivo(&dlg);
    dlg.ShowModal();
    // A lista do Dispositivo relê quem está escondida na próxima vez que abrir
    StudioMochilaPanel::avisar();
}

} // namespace

wxWindow* StudioMochilaPanel::montar_contas(wxWindow* pai)
{
    auto* p = new wxPanel(pai);
    const int b = FromDIP(14);
    auto* raiz = new wxBoxSizer(wxVERTICAL);
    auto* topo = new wxBoxSizer(wxHORIZONTAL);
    auto* t = new wxStaticText(p, wxID_ANY, tx("Conexões"));
    t->SetFont(t->GetFont().Bold().Scaled(1.25f));
    topo->Add(t, 0, wxALIGN_CENTER_VERTICAL);
    topo->AddStretchSpacer();
    auto* nova = botao_laranja(p, "+ Nova conexão");
    nova->Bind(wxEVT_BUTTON, [this, nova](wxCommandEvent&) {
        wxMenu menu;
        auto item = [&](const std::string& rotulo, std::function<void()> f) {
            const int id = wxWindow::NewControlId();
            menu.Append(id, tx(rotulo));
            menu.Bind(wxEVT_MENU, [f](wxCommandEvent&) { wxGetApp().CallAfter(f); }, id);
        };
        NetworkAgent* agente = wxGetApp().getAgent();
        if (!(agente && agente->is_user_login(ORCA_CLOUD_PROVIDER)))
            item("Portal Mochila de Nerd - entrar com a conta dos Mochileiros", []() { wxGetApp().ShowUserLogin(true); });
        item("Bambu Lab - entrar com uma conta", [this]() {
            NetworkAgent* a = wxGetApp().getAgent();
            if (a && a->is_user_login(BBL_CLOUD_PROVIDER)) outra_conta_bambu();
            else wxGetApp().studio_ligar_conta_bambu();
        });
        item("Anycubic - conta neste computador", [this]() { ligar_anycubic(); });
        item("Anycubic - conta no portal (Fábrica)", []() { wxGetApp().studio_ligar_anycubic_no_portal(); });
        menu.AppendSeparator();
        item("Snapmaker, Creality, Flashforge, Wondermaker, Elegoo, Prusa ou Klipper", [this]() { ligar_impressora(); });
        item("Cadastro avançado do Orca (por IP)", []() { wxGetApp().studio_impressora_na_rede(); });
        nova->PopupMenu(&menu, 0, nova->GetSize().GetHeight());
    });
    topo->Add(nova, 0, wxALIGN_CENTER_VERTICAL);
    raiz->Add(topo, 0, wxEXPAND | wxALL, b);
    auto* aviso = new wxStaticText(p, wxID_ANY, tx("As conexões ficam só neste computador; com a Fábrica, dá para levar uma conta para o portal."));
    aviso->SetForegroundColour(CINZA);
    raiz->Add(aviso, 0, wxLEFT | wxRIGHT | wxBOTTOM, b);
    m_bambu_contas = new wxBoxSizer(wxVERTICAL);   // 1.12.09: guarda os cartões das conexões
    raiz->Add(m_bambu_contas, 0, wxEXPAND | wxLEFT | wxRIGHT, b);
    m_contas_painel = p;
    p->SetSizer(raiz);
    return p;
}

wxWindow* StudioMochilaPanel::montar_versao(wxWindow* pai)
{
    auto* p = new wxPanel(pai);
    const int b = FromDIP(14), m = FromDIP(16);
    auto* grade = new wxFlexGridSizer(2, FromDIP(14), FromDIP(14));
    grade->AddGrowableCol(0, 1);
    grade->AddGrowableCol(1, 1);
    auto titulo = [](wxWindow* c, const char* t) {
        auto* s = new wxStaticText(c, wxID_ANY, tx(t));
        s->SetFont(s->GetFont().Bold());
        s->SetForegroundColour(CINZA);
        return s;
    };

    // Versão
    {
        auto* c = cartao(p);
        auto* s = new wxBoxSizer(wxVERTICAL);
        s->Add(titulo(c, "VERSÃO DO STUDIO"), 0, wxBOTTOM, FromDIP(8));
        m_versao = new wxStaticText(c, wxID_ANY, tx(GUI_App::studio_versao_na_tela()));
        m_versao->SetFont(m_versao->GetFont().Bold().Scaled(2.2f));
        s->Add(m_versao, 0, wxBOTTOM, FromDIP(4));
        m_versao_situacao = new wxStaticText(c, wxID_ANY, wxEmptyString);
        s->Add(m_versao_situacao, 0, wxBOTTOM, FromDIP(12));
        auto* bv = new wxBoxSizer(wxHORIZONTAL);
        auto* procurar = botao_laranja(c, "Procurar versão nova");
        procurar->Bind(wxEVT_BUTTON, [](wxCommandEvent&) { wxGetApp().studio_procurar_versao_nova(true); });
        auto* copiar = new wxButton(c, wxID_ANY, tx("Copiar dados para o suporte"));
        copiar->SetToolTip(tx("Copia a versão, o sistema e a conta para colar na conversa com a equipe."));
        copiar->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { copiar_para_o_suporte(); });
        bv->Add(procurar, 0, wxRIGHT, FromDIP(6));
        bv->Add(copiar, 0);
        s->Add(bv, 0);
        auto* d = new wxStaticText(c, wxID_ANY, tx("O Copiar junta a versão, o sistema e a conta para colar na conversa com a equipe."));
        d->SetForegroundColour(CINZA);
        s->Add(d, 0, wxTOP, FromDIP(8));
        auto* f = new wxBoxSizer(wxVERTICAL);
        f->Add(s, 1, wxEXPAND | wxALL, m);
        c->SetSizer(f);
        grade->Add(c, 1, wxEXPAND);
    }
    // Ajustes do Nerd
    {
        auto* c = cartao(p);
        auto* s = new wxBoxSizer(wxVERTICAL);
        s->Add(titulo(c, "AJUSTES DO NERD"), 0, wxBOTTOM, FromDIP(8));
        m_ajustes = new wxStaticText(c, wxID_ANY, wxEmptyString);
        m_ajustes->SetFont(m_ajustes->GetFont().Bold().Scaled(1.3f));
        s->Add(m_ajustes, 0, wxBOTTOM, FromDIP(8));
        auto* d = new wxStaticText(c, wxID_ANY, tx("Ficam nas configurações do processo, na aba Mochila de Nerd 3D. "
                                                   "O Studio avisa quando chegam ajustes novos."));
        d->SetForegroundColour(CINZA);
        d->Wrap(FromDIP(280));   // 1.12.27: em 420 cortava ("na aba Mochila de")
        s->Add(d, 0, wxBOTTOM, FromDIP(12));
        auto* conferir = new wxButton(c, wxID_ANY, tx("Procurar ajustes novos"));
        conferir->Bind(wxEVT_BUTTON, [](wxCommandEvent&) { wxGetApp().studio_conferir_ajustes_novos(true); });
        s->Add(conferir, 0);
        auto* f = new wxBoxSizer(wxVERTICAL);
        f->Add(s, 1, wxEXPAND | wxALL, m);
        c->SetSizer(f);
        grade->Add(c, 1, wxEXPAND);
    }
    // O que mudou
    {
        auto* c = cartao(p);
        auto* s = new wxBoxSizer(wxVERTICAL);
        s->Add(titulo(c, "O QUE MUDOU NESTA VERSÃO"), 0, wxBOTTOM, FromDIP(8));
        auto* l = new wxStaticText(c, wxID_ANY, tx("• Fila deste computador: quando a Bambu barra o envio direto (código -26), a placa vai sozinha pelo portal para a mesma impressora (1.12.27)\n"
                                                     "• Textos que cortavam em Versão e ajuda e o \"Imprimindo - 0%\" acertados (1.12.27)\n"
                                                     "• Fila deste computador: a impressão que terminou enche a barra e espera o ✓ Está ok, aí fica Concluída; o andamento chega de todas as impressoras (1.12.27)\n"
                                                     "• O arquivo mandado leva o nome do projeto e o da placa (sem nome, projeto_plate_N) (1.12.27)\n"
                                                     "• No tema escuro, a placa escolhida na fila fica destacada em laranja (1.12.27)\n"
                                                     "• As listas de escolha (impressora, como vai, pedido...) seguem o tema escuro: a linha sob a seta fica legível (1.12.27)\n"
                                                     "• Pedidos na Mochila de Nerd: Em nome de escolhe por qual conta sai o pedido, já com a pessoal (1.12.26)\n"
                                                     "• Quando a Bambu barra o envio direto (código -26), a fila diz isso e oferece Mandar pelo portal com um toque (1.12.26)\n"
                                                     "• Nova ordem: cada placa marcada tem a sua quantidade de mesas, e a Fila junta as iguais numa linha (1.12.25)\n"
                                                     "• Imprimir numa impressora que veio no arquivo, sem endereço de envio, abre direto o Imprimir como Mochileiro (1.12.25)\n"
                                                     "• Tema escuro: botões, a linha escolhida da fila e o cartão da tela inicial legíveis; Imprimir como Mochileiro apagado fica cinza (1.12.24)\n"
                                                     "• Tema escuro nas telas da Mochila de Nerd: cartões, listas e janelas acompanham o tema (1.12.23)\n"
                                                     "• Impressora de outro modelo não recebe: o arquivo fatiado para A1 não vai para A1 mini (1.12.23)\n"
                                                     "• Janela da mesa com peça mais larga e legível, botão laranja só depois de marcar a caixinha (1.12.22)\n"
                                                     "• Mesa com peça: o Imprimir agora pergunta e marca a mesa limpa na Farm antes de mandar, sem abrir o portal (1.12.21)\n"
                                                     "• Pedidos na Mochila de Nerd: placas agrupadas por projeto, cores em bolinhas e nada passa da tela (1.12.20)\n• Pôr no pedido mostra uma barra de progresso placa a placa, e o Studio fica livre enquanto envia (1.12.20)\n• ⟳ Atualizar nas abas da Mochila de Nerd 3D (também F5), e elas se atualizam sozinhas a cada minuto (1.12.20)\n• Imprimir na Mochila de Nerd: cada placa leva só as cores que ela usa de verdade (1.12.19)\n• Pedidos na Mochila de Nerd: o orçamento chega com Aprovar, Não aprovar e Tenho dúvida (1.12.19)\n• A janela Imprimir como Mochileiro rola quando não cabe na tela: os botões ficam sempre à vista (1.12.19)\n• Na fila deste computador, a impressora que terminou fica Mesa com peça até alguém confirmar ✓ Mesa limpa (1.12.18)\n• A fila deste computador espera a impressora passar as informações antes de mandar, e repete o envio se a Bambu pedir (1.12.18)\n• Quando um envio dá erro, a janela oferece Mandar o erro para o portal, com o registro do Studio (1.12.17)\n• Se a nuvem da Bambu recusar o envio (código -26), o Studio tenta sozinho pela rede local (1.12.17)\n"
                                                     "• Imprimir na Mochila de Nerd: a placa fatiada vai para um pedido em montagem, que você envia para orçamento na aba Pedidos na Mochila de Nerd (1.12.16)\n"
                                                     "• Minha Fábrica na Plataforma de A a Z com o nome do Dispositivo, e a situação real das impressoras deste computador (1.12.16)\n"
                                                     "• Todas as placas de uma vez: Imprimir como Mochileiro com Placas: Todas, pelo portal (uma ordem) ou na fila deste computador (um grupo) (1.12.15)\n"
                                                     "• Entrar em outra conta Bambu Lab não fecha mais o Studio (1.12.14)\n"
                                                   "• Dispositivo igual ao do Orca: contas, impressoras na rede e Câmeras e comandos ficam em Conexões (1.12.13)\n"
                                                   "• Várias contas Bambu Lab: entrar em outra conta sem cair na anterior (1.12.13)\n"
                                                   "• As impressoras da conta Bambu aparecem na conexão dela (1.12.13)\n"
                                                   "• Cores no mesmo jeito do Imprimir placa do Orca (1.12.12)\n"
                                                   "• Origem antes da impressora e a lista de A a Z (1.12.12)\n"
                                                   "• Rolos da AMS também pela Farm nas impressoras que estão no portal (1.12.12)\n"
                                                   "• Mandar para a impressora no molde do Imprimir placa, com os rolos da AMS\n"
                                                   "• Aviso de rolo acabando e de material diferente; o rolo escolhido fica lembrado\n"
                                                   "• Conexões: os botões sempre à vista e o cartão todo abre o Ver impressoras\n"
                                                   "• Ver impressoras com os rolos de cada uma\n"
                                                   "• Com erro: o motivo em português e o que fazer\n"
                                                   "• Quantidade ao imprimir e a fila agrupada (1.12.10)"));
        s->Add(l, 0);
        auto* f = new wxBoxSizer(wxVERTICAL);
        f->Add(s, 1, wxEXPAND | wxALL, m);
        c->SetSizer(f);
        grade->Add(c, 1, wxEXPAND);
    }
    // Ajuda
    {
        auto* c = cartao(p);
        auto* s = new wxBoxSizer(wxVERTICAL);
        s->Add(titulo(c, "AJUDA"), 0, wxBOTTOM, FromDIP(8));
        auto portal = []() {
            std::string url = wxGetApp().studio_endereco_do_portal();
            return url.empty() ? std::string("https://mochiladenerd.com.br") : url;
        };
        auto* g = new wxGridSizer(1, FromDIP(6), FromDIP(6));   // 1.12.27: em duas colunas o "Abrir o portal" cortava
        auto atalho = [&](const char* rotulo, std::function<void()> f) {
            auto* bt = new wxButton(c, wxID_ANY, tx(rotulo), wxDefaultPosition, wxSize(-1, FromDIP(34)));
            bt->Bind(wxEVT_BUTTON, [f](wxCommandEvent&) { f(); });
            g->Add(bt, 1, wxEXPAND);
        };
        atalho("Abrir o portal Mochila de Nerd", [portal]() { wxLaunchDefaultBrowser(tx(portal())); });
        atalho("Falar com a equipe", [portal]() { wxLaunchDefaultBrowser(tx(portal() + "/contato")); });
        atalho("Mochileiros Maker 3D", [portal]() { wxLaunchDefaultBrowser(tx(portal() + "/maker")); });
        atalho("Wiki do Orca", []() { wxLaunchDefaultBrowser(tx("https://orcaslicer.com/wiki")); });
        s->Add(g, 0, wxEXPAND);
        auto* f = new wxBoxSizer(wxVERTICAL);
        f->Add(s, 1, wxEXPAND | wxALL, m);
        c->SetSizer(f);
        grade->Add(c, 1, wxEXPAND);
    }
    auto* raiz = new wxBoxSizer(wxVERTICAL);
    raiz->Add(grade, 0, wxEXPAND | wxALL, b);
    p->SetSizer(raiz);
    return p;
}

void StudioMochilaPanel::atualizar()
{
    const std::string nova = wxGetApp().studio_versao_nova;
    m_versao_situacao->SetLabel(nova.empty() ? tx("● Toque em Procurar versão nova para conferir no portal.")
                                             : tx("● Versão nova no portal: " + nova + ". Toque em Procurar versão nova para baixar."));
    m_versao_situacao->SetForegroundColour(nova.empty() ? VERDE : LARANJA);
    m_ajustes->SetLabel(tx(wxGetApp().studio_resumo_dos_ajustes()));

    encher_contas();
    encher_fila();
    encher_impressoras();
    mostrar_detalhes();
    Layout();
    FitInside();
}

void StudioMochilaPanel::encher_contas()
{
    NetworkAgent* agente = wxGetApp().getAgent();
    std::vector<Conexao> conexoes;

    // Portal
    if (agente && agente->is_user_login(ORCA_CLOUD_PROVIDER)) {
        std::string quem = agente->get_user_nickname(ORCA_CLOUD_PROVIDER);
        if (quem.empty()) quem = agente->get_user_name(ORCA_CLOUD_PROVIDER);
        Conexao c{"MN", LARANJA, "Portal Mochila de Nerd", quem.empty() ? "Conta dos Mochileiros" : quem, "Ligada", VERDE};
        if (DeviceManager* dev = wxGetApp().getDeviceManager()) {
            for (auto& par : dev->get_my_machine_list()) {
                MachineObject* obj = par.second;
                // 1.12.10: as da conta Bambu que também estão na Farm contam aqui e na conexão da Bambu
                if (!obj || !(obj->studio_do_portal || obj->studio_tambem_no_portal)) continue;
                std::string sit = !obj->is_online() ? "Desligada" : obj->studio_situacao.empty() ? situacao_da_impressora(obj) : obj->studio_situacao;
                if (obj->studio_tambem_no_portal) sit += " (também na conta Bambu)";
                StudioHoras::pedir(obj->get_dev_id());
                c.imps.push_back({nome_da_impressora(obj), into_u8(obj->get_printer_type_display_str()), sit, StudioHoras::texto(obj->get_dev_id()),
                                  obj->get_dev_id()});
            }
        }
        c.menu.push_back({"Abrir o portal", []() {
            std::string url = wxGetApp().studio_endereco_do_portal();
            wxLaunchDefaultBrowser(tx(url.empty() ? std::string("https://mochiladenerd.com.br") : url));
        }});
        conexoes.push_back(c);
    }

    // Bambu: uma conta ativa na nuvem por vez; as outras ficam guardadas
    const bool bambu = agente && agente->is_user_login(BBL_CLOUD_PROVIDER);
    if (bambu) StudioMarcas::bambu_guardar_a_ativa();
    for (const auto& cb : StudioMarcas::contas_bambu()) {
        const std::string uid = cb.uid;
        Conexao c{"BL", VERDE, "Bambu Lab - " + (cb.nome.empty() ? cb.uid : cb.nome), "", "", VERDE};
        if (cb.ativa && bambu) {
            c.sub    = "Conta ativa na nuvem - neste computador";
            c.estado = "Ligada";
            for (MachineObject* obj : impressoras_da_conta()) {
                StudioHoras::pedir(obj->get_dev_id());
                c.imps.push_back({nome_da_impressora(obj), obj->printer_type.empty() ? "" : nome_do_modelo(obj->printer_type),
                                  situacao_da_impressora(obj) + (obj->is_lan_mode_printer() ? " (rede local)" : "") +
                                      (obj->studio_tambem_no_portal ? " - também no portal" : ""),
                                  StudioHoras::texto(obj->get_dev_id()), obj->get_dev_id()});
            }
            c.menu.push_back({"Levar para o portal (Fábrica)", []() { wxGetApp().studio_levar_bambu_ao_portal(); }});
            c.menu.push_back({"Desligar deste computador", []() { wxGetApp().studio_desligar_conta_bambu(); }});
        } else {
            c.sub        = "Guardada - toque em Usar esta para ativar";
            c.estado     = "Guardada";
            c.estado_cor = CINZA;
            c.qtd        = "Ative a conta para ver as impressoras dela.";
            c.menu.push_back({"Usar esta", [uid]() {
                std::string texto;
                if (!StudioMarcas::bambu_usar(uid, texto)) {
                    MessageDialog(wxGetApp().mainframe, tx(texto), tx("Conta Bambu Lab"), wxOK).ShowModal();
                    abrir_login_de_outra_conta_bambu();
                }
                StudioMochilaPanel::avisar();
            }});
            c.menu.push_back({"Esquecer esta conta", [uid]() { StudioMarcas::bambu_esquecer(uid); StudioMochilaPanel::avisar(); }});
        }
        conexoes.push_back(c);
    }
    // Conta Bambu ligada que ainda não está na lista guardada (o plug-in entrou por fora)
    if (bambu && StudioMarcas::contas_bambu().empty()) {
        Conexao c{"BL", VERDE, "Bambu Lab - " + agente->get_user_name(BBL_CLOUD_PROVIDER), "Conta ativa na nuvem - neste computador", "Ligada", VERDE};
        for (MachineObject* obj : impressoras_da_conta())
            c.imps.push_back({nome_da_impressora(obj), obj->printer_type.empty() ? "" : nome_do_modelo(obj->printer_type),
                              situacao_da_impressora(obj) + (obj->studio_tambem_no_portal ? " - também no portal" : ""),
                              StudioHoras::texto(obj->get_dev_id()), obj->get_dev_id()});
        c.menu.push_back({"Levar para o portal (Fábrica)", []() { wxGetApp().studio_levar_bambu_ao_portal(); }});
        c.menu.push_back({"Desligar deste computador", []() { wxGetApp().studio_desligar_conta_bambu(); }});
        conexoes.push_back(c);
    }

    // Anycubic
    const auto marcas_v = StudioMarcas::impressoras();
    for (const auto& ca : StudioMarcas::contas_anycubic()) {
        Conexao c{"AC", AZUL, "Anycubic - " + ca.apelido, ca.email.empty() ? "Nuvem da Anycubic - neste computador" : ca.email,
                  ca.erro.empty() ? "Ligada" : "Entrar de novo", ca.erro.empty() ? VERDE : VERMELHO};
        if (!ca.erro.empty()) c.sub = ca.erro;
        for (const auto& m : marcas_v)
            if (m.de_onde == "Nuvem Anycubic - " + ca.apelido)
                c.imps.push_back({m.nome, m.modelo, situacao_da_marca(m), m.horas, m.chave});
        const int id = ca.id;
        const std::string apelido = ca.apelido;
        c.menu.push_back({"Entrar de novo", [this]() { ligar_anycubic(); }});
        c.menu.push_back({"Ligar no portal (Fábrica)", []() { wxGetApp().studio_ligar_anycubic_no_portal(); }});
        c.menu.push_back({"Desligar deste computador", [id, apelido]() {
            MessageDialog dlg(wxGetApp().mainframe, tx("Desligar a conta Anycubic " + apelido + " deste computador?"), tx("Anycubic"), wxYES_NO);
            dlg.SetButtonLabel(wxID_YES, tx("Desligar"));
            dlg.SetButtonLabel(wxID_NO, tx("Deixar"));
            if (dlg.ShowModal() == wxID_YES) StudioMarcas::anycubic_sair(id);
        }});
        conexoes.push_back(c);
    }

    // 1.12.13: impressora Anycubic lida sem a conta no arquivo (a gravação tinha falhado): mostra a conexão e pede entrar de novo
    {
        std::set<std::string> ja;
        for (const auto& ca : StudioMarcas::contas_anycubic()) ja.insert("Nuvem Anycubic - " + ca.apelido);
        std::map<std::string, Conexao> soltas;
        for (const auto& m : marcas_v) {
            if (m.marca != "Anycubic" || m.de_onde.rfind("Nuvem Anycubic", 0) != 0 || ja.count(m.de_onde)) continue;
            auto it = soltas.find(m.de_onde);
            if (it == soltas.end()) {
                Conexao c{"AC", AZUL, "Anycubic - " + m.de_onde.substr(std::min<size_t>(m.de_onde.size(), 17)),
                          "Nuvem da Anycubic - neste computador", "Entrar de novo", VERMELHO};
                c.menu.push_back({"Entrar de novo", [this]() { ligar_anycubic(); }});
                it = soltas.emplace(m.de_onde, c).first;
            }
            it->second.imps.push_back({m.nome, m.modelo, situacao_da_marca(m), m.horas, m.chave});
        }
        for (auto& par : soltas) conexoes.push_back(par.second);
    }

    // Outras marcas (cada impressora é uma conexão)
    for (const auto& r : StudioMarcas::na_rede()) {
        std::string sig = r.marca.size() >= 2 ? r.marca.substr(0, 2) : r.marca;
        for (char& ch : sig) ch = (char) std::toupper((unsigned char) ch);
        Conexao c{sig, wxColour(90, 90, 90), r.nome + " - " + r.marca + (r.modelo.empty() ? "" : " " + r.modelo),
                  StudioMarcas::jeito_pela_nuvem(r.jeito) ? "Nuvem " + StudioMarcas::texto_do_jeito(r.jeito)
                                                          : StudioMarcas::texto_do_jeito(r.jeito) + " - " + r.endereco,
                  "Ligada", VERDE};
        for (const auto& m : marcas_v)
            if (m.chave == "REDE" + std::to_string(r.id)) {
                c.imps.push_back({m.nome, m.modelo, situacao_da_marca(m), m.horas, m.chave});
                if (m.situacao == "desligada") { c.estado = "Desligada"; c.estado_cor = VERMELHO; }
            }
        const int id = r.id;
        const std::string nome = r.nome;
        c.menu.push_back({"Tirar deste computador", [id, nome]() {
            MessageDialog dlg(wxGetApp().mainframe, tx("Tirar " + nome + " deste computador?"), tx("Impressora"), wxYES_NO);
            dlg.SetButtonLabel(wxID_YES, tx("Tirar"));
            dlg.SetButtonLabel(wxID_NO, tx("Deixar"));
            if (dlg.ShowModal() == wxID_YES) StudioMarcas::tirar_na_rede(id);
        }});
        conexoes.push_back(c);
    }

    // Só remonta os cartões quando o que mostram mudou
    std::string assinatura;
    for (const auto& c : conexoes) {
        assinatura += c.nome + c.sub + c.estado + std::to_string(c.imps.size()) + "|";
        for (const auto& i : c.imps) assinatura += i.situacao + i.horas + ";";
    }
    if (m_conexoes_montadas && assinatura == m_conexoes_assinatura) return;
    m_conexoes_montadas   = true;
    m_conexoes_assinatura = assinatura;

    wxWindow* p = m_contas_painel;
    p->Freeze();
    m_bambu_contas->Clear(true);
    if (conexoes.empty()) {
        auto* v = new wxStaticText(p, wxID_ANY, tx("Nenhuma conexão ainda. Toque em + Nova conexão para ligar o portal, "
                                                   "uma conta Bambu Lab ou Anycubic, ou uma impressora de outra marca."));
        v->SetForegroundColour(CINZA);
        m_bambu_contas->Add(v, 0, wxTOP, FromDIP(10));
    }
    for (const auto& c : conexoes) {
        auto* card = cartao(p);
        auto* l = new wxBoxSizer(wxHORIZONTAL);
        auto* sig = new wxPanel(card, wxID_ANY, wxDefaultPosition, wxSize(FromDIP(44), FromDIP(44)));
        sig->SetBackgroundColour(c.cor);
        auto* sigt = new wxStaticText(sig, wxID_ANY, tx(c.sigla));
        sigt->SetForegroundColour(*wxWHITE);
        sigt->SetFont(sigt->GetFont().Bold().Scaled(1.15f));
        auto* ss = new wxBoxSizer(wxVERTICAL);
        ss->AddStretchSpacer();
        ss->Add(sigt, 0, wxALIGN_CENTER_HORIZONTAL);
        ss->AddStretchSpacer();
        sig->SetSizer(ss);
        l->Add(sig, 0, wxALIGN_CENTER_VERTICAL | wxALL, FromDIP(10));

        auto* meio = new wxBoxSizer(wxVERTICAL);
        auto* linha1 = new wxBoxSizer(wxHORIZONTAL);
        auto* nome = new wxStaticText(card, wxID_ANY, tx(c.nome));
        nome->SetFont(nome->GetFont().Bold().Scaled(1.1f));
        linha1->Add(nome, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
        auto* est = new wxStaticText(card, wxID_ANY, tx(c.estado));
        est->SetForegroundColour(c.estado_cor);
        est->SetFont(est->GetFont().Bold());
        linha1->Add(est, 0, wxALIGN_CENTER_VERTICAL);
        meio->Add(linha1, 0);
        auto* sub = new wxStaticText(card, wxID_ANY, tx(c.sub));
        sub->SetForegroundColour(CINZA);
        meio->Add(sub, 0, wxTOP, FromDIP(2));
        l->Add(meio, 1, wxALIGN_CENTER_VERTICAL);

        const std::string qtd = c.imps.empty() ? std::string()
                                               : std::to_string(c.imps.size()) + (c.imps.size() == 1 ? " impressora" : " impressoras");
        auto* q = new wxStaticText(card, wxID_ANY, tx(qtd));
        l->Add(q, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(10));
        auto* ver = botao_laranja(card, "Ver impressoras");
        const Conexao copia = c;
        ver->Bind(wxEVT_BUTTON, [this, copia](wxCommandEvent&) { ver_impressoras(this, copia); });
        l->Add(ver, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        if (!c.menu.empty()) {
            auto* mais = new wxButton(card, wxID_ANY, tx("⋯"), wxDefaultPosition, wxSize(FromDIP(36), -1));
            const auto acoes = c.menu;
            mais->Bind(wxEVT_BUTTON, [mais, acoes](wxCommandEvent&) {
                wxMenu menu;
                for (const auto& a : acoes) {
                    const int id = wxWindow::NewControlId();
                    menu.Append(id, tx(a.first));
                    auto f = a.second;
                    menu.Bind(wxEVT_MENU, [f](wxCommandEvent&) { wxGetApp().CallAfter(f); }, id);
                }
                mais->PopupMenu(&menu, 0, mais->GetSize().GetHeight());
            });
            l->Add(mais, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(10));
        }
        card->SetSizer(l);
        // 1.12.11 (Hugo, 19/12/2026: "os botões para ver a impressora não estão abrindo"): tocar em qualquer parte do cartão
        // também abre o Ver impressoras.
        for (wxWindow* w : std::vector<wxWindow*>{card, sig, sigt, nome, est, sub, q}) {
            w->SetCursor(wxCursor(wxCURSOR_HAND));
            w->Bind(wxEVT_LEFT_UP, [this, copia](wxMouseEvent&) { ver_impressoras(this, copia); });
        }
        m_bambu_contas->Add(card, 0, wxEXPAND | wxBOTTOM, FromDIP(8));
    }
    p->Layout();
    p->Thaw();
    Layout();
    FitInside();
}

// 1.12.13 (Hugo 20/12/2026, "aceitou apenas uma conta"): sai da conta Bambu ativa, espera o plug-in terminar de
// sair (até 10 s) e abre o login da Bambu sem a sessão guardada, para dar para entrar em outra conta.
static void abrir_login_de_outra_conta_bambu()
{
    StudioMarcas::bambu_guardar_a_ativa();
    wxGetApp().request_user_logout(BBL_CLOUD_PROVIDER, true);
    auto* t = new wxTimer();
    auto voltas = std::make_shared<int>(0);
    t->Bind(wxEVT_TIMER, [t, voltas](wxTimerEvent&) {
        NetworkAgent* a = wxGetApp().getAgent();
        if (a && a->is_user_login(BBL_CLOUD_PROVIDER) && ++*voltas < 20) return;
        t->Stop();
        // 1.12.14: o login abre fora do evento do relógio (uma janela modal dentro dele fechava o Studio) e o relógio
        // é apagado depois.
        wxGetApp().CallAfter([t]() {
            delete t;
            ZUserLogin::s_studio_limpar_sessao = true;
            wxGetApp().studio_ligar_conta_bambu();
            ZUserLogin::s_studio_limpar_sessao = false;
            StudioMochilaPanel::avisar();
        });
    });
    t->Start(500);
}

void StudioMochilaPanel::outra_conta_bambu()
{
    // Guarda o login da conta ativa para trocar de volta depois e abre o login da Bambu para a outra.
    StudioMarcas::bambu_guardar_a_ativa();
    MessageDialog dlg(this, tx("A conta ativa fica guardada neste computador: depois é só tocar em Usar esta para voltar a ela.\n\n"
                               "O Studio sai da conta ativa e abre o login da Bambu para você entrar na outra."),
                      tx("Outra conta Bambu Lab"), wxOK | wxCANCEL);
    dlg.SetButtonLabel(wxID_OK, tx("Entrar em outra conta"));
    if (dlg.ShowModal() != wxID_OK) return;
    abrir_login_de_outra_conta_bambu();
}

void StudioMochilaPanel::ligar_anycubic()
{
    wxDialog dlg(this, wxID_ANY, tx("Ligar conta Anycubic"));
    auto* raiz = new wxBoxSizer(wxVERTICAL);
    const int b = FromDIP(14);
    auto* t = new wxStaticText(&dlg, wxID_ANY, tx("Entre com a conta da Anycubic (a mesma do app e do Anycubic Slicer).\n"
                                                  "A senha não fica guardada: o Studio guarda só o acesso, neste computador."));
    raiz->Add(t, 0, wxALL, b);
    raiz->Add(new wxStaticLine(&dlg), 0, wxEXPAND | wxLEFT | wxRIGHT, b);
    auto* g = new wxFlexGridSizer(2, FromDIP(8), FromDIP(10));
    g->AddGrowableCol(1, 1);
    auto* email = new wxTextCtrl(&dlg, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(FromDIP(300), -1));
    auto* senha = new wxTextCtrl(&dlg, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, wxTE_PASSWORD);
    auto* apelido = new wxTextCtrl(&dlg, wxID_ANY);
    apelido->SetHint(tx("ex.: Loja, Casa"));
    g->Add(new wxStaticText(&dlg, wxID_ANY, tx("E-mail")), 0, wxALIGN_CENTER_VERTICAL);
    g->Add(email, 1, wxEXPAND);
    g->Add(new wxStaticText(&dlg, wxID_ANY, tx("Senha")), 0, wxALIGN_CENTER_VERTICAL);
    g->Add(senha, 1, wxEXPAND);
    g->Add(new wxStaticText(&dlg, wxID_ANY, tx("Apelido")), 0, wxALIGN_CENTER_VERTICAL);
    g->Add(apelido, 1, wxEXPAND);
    raiz->Add(g, 0, wxEXPAND | wxALL, b);
    auto* resposta = new wxStaticText(&dlg, wxID_ANY, wxEmptyString);
    raiz->Add(resposta, 0, wxLEFT | wxRIGHT, b);
    raiz->Add(new wxStaticLine(&dlg), 0, wxEXPAND | wxALL, b);
    auto* botoes = new wxBoxSizer(wxHORIZONTAL);
    auto* ok = new wxButton(&dlg, wxID_ANY, tx("Ligar conta"));
    ok->SetBackgroundColour(LARANJA);
    ok->SetForegroundColour(*wxWHITE);
    botoes->Add(ok, 0, wxRIGHT, FromDIP(8));
    botoes->Add(new wxButton(&dlg, wxID_CANCEL, tx("Cancelar")), 0);
    raiz->Add(botoes, 0, wxLEFT | wxRIGHT | wxBOTTOM, b);
    dlg.SetSizerAndFit(raiz);
    dlg.CentreOnParent();
    ok->Bind(wxEVT_BUTTON, [&](wxCommandEvent&) {
        const std::string e = into_u8(email->GetValue()), s = into_u8(senha->GetValue()), a = into_u8(apelido->GetValue());
        ok->Disable();
        resposta->SetForegroundColour(CINZA);
        resposta->SetLabel(tx("Entrando na Anycubic..."));
        dlg.Layout();
        wxWeakRef<wxDialog> fraco(&dlg);
        std::thread([e, s, a, fraco, resposta, ok]() {
            std::string texto;
            const bool deu = StudioMarcas::anycubic_entrar(e, s, a, texto);
            wxGetApp().CallAfter([deu, texto, fraco, resposta, ok]() {
                if (!fraco) return;
                if (deu) {
                    MessageDialog(fraco.get(), tx(texto), tx("Anycubic"), wxOK | wxICON_INFORMATION).ShowModal();
                    fraco->EndModal(wxID_OK);
                    return;
                }
                resposta->SetForegroundColour(VERMELHO);
                resposta->SetLabel(tx(texto));
                resposta->Wrap(fraco->FromDIP(420));
                ok->Enable();
                fraco->Fit();
            });
        }).detach();
    });
    studio_tema_vivo(&dlg);
    dlg.ShowModal();
    StudioMochilaPanel::avisar();
}

void StudioMochilaPanel::ligar_impressora()
{
    // Os três passos do desenho (tela 20): a marca, o jeito (o recomendado primeiro) e onde achar a impressora.
    const auto& marcas = StudioMarcas::marcas();
    wxDialog dlg(this, wxID_ANY, tx("Ligar impressora"), wxDefaultPosition, wxDefaultSize, wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER);
    const int b = FromDIP(14);
    auto* raiz = new wxBoxSizer(wxVERTICAL);
    auto passo = [&](const char* t) {
        auto* s = new wxStaticText(&dlg, wxID_ANY, tx(t));
        s->SetFont(s->GetFont().Bold());
        raiz->Add(s, 0, wxLEFT | wxRIGHT | wxTOP, b);
    };
    passo("1. Marca");
    wxArrayString nomes;
    for (const auto& m : marcas) nomes.Add(tx(m.nome));
    auto* marca = new StudioEscolha(&dlg, wxID_ANY, wxDefaultPosition, wxDefaultSize, nomes);
    marca->SetSelection(0);
    raiz->Add(marca, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(6));
    auto* exemplos = new wxStaticText(&dlg, wxID_ANY, wxEmptyString);
    exemplos->SetForegroundColour(CINZA);
    raiz->Add(exemplos, 0, wxLEFT | wxRIGHT | wxTOP, FromDIP(4));
    raiz->AddSpacer(FromDIP(4));
    passo("2. Como ligar");
    auto* jeito = new StudioEscolha(&dlg, wxID_ANY);
    raiz->Add(jeito, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(6));
    auto* jeito_txt = new wxStaticText(&dlg, wxID_ANY, wxEmptyString);
    jeito_txt->SetForegroundColour(CINZA);
    raiz->Add(jeito_txt, 0, wxLEFT | wxRIGHT | wxTOP, FromDIP(4));
    raiz->AddSpacer(FromDIP(4));
    passo("3. Onde está a impressora");
    auto* g = new wxFlexGridSizer(2, FromDIP(8), FromDIP(10));
    g->AddGrowableCol(1, 1);
    auto* end_rot = new wxStaticText(&dlg, wxID_ANY, tx("IP"));
    auto* end_l = new wxBoxSizer(wxHORIZONTAL);
    auto* endereco = new wxTextCtrl(&dlg, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(FromDIP(260), -1));
    auto* procurar = new wxButton(&dlg, wxID_ANY, tx("Procurar na rede"));
    end_l->Add(endereco, 1, wxRIGHT, FromDIP(6));
    end_l->Add(procurar, 0);
    auto* chave = new wxTextCtrl(&dlg, wxID_ANY);
    auto* usuario = new wxTextCtrl(&dlg, wxID_ANY);
    auto* senha = new wxTextCtrl(&dlg, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, wxTE_PASSWORD);
    auto* nome = new wxTextCtrl(&dlg, wxID_ANY);
    auto* modelo = new wxTextCtrl(&dlg, wxID_ANY);
    auto* chave_rot = new wxStaticText(&dlg, wxID_ANY, tx("Chave (API key)"));
    auto* usuario_rot = new wxStaticText(&dlg, wxID_ANY, tx("Usuário"));
    auto* senha_rot = new wxStaticText(&dlg, wxID_ANY, tx("Senha"));
    g->Add(end_rot, 0, wxALIGN_CENTER_VERTICAL);
    g->Add(end_l, 1, wxEXPAND);
    g->Add(chave_rot, 0, wxALIGN_CENTER_VERTICAL);
    g->Add(chave, 1, wxEXPAND);
    g->Add(usuario_rot, 0, wxALIGN_CENTER_VERTICAL);
    g->Add(usuario, 1, wxEXPAND);
    g->Add(senha_rot, 0, wxALIGN_CENTER_VERTICAL);
    g->Add(senha, 1, wxEXPAND);
    g->Add(new wxStaticText(&dlg, wxID_ANY, tx("Nome")), 0, wxALIGN_CENTER_VERTICAL);
    g->Add(nome, 1, wxEXPAND);
    g->Add(new wxStaticText(&dlg, wxID_ANY, tx("Modelo")), 0, wxALIGN_CENTER_VERTICAL);
    g->Add(modelo, 1, wxEXPAND);
    raiz->Add(g, 0, wxEXPAND | wxALL, b);
    auto* resposta = new wxStaticText(&dlg, wxID_ANY, wxEmptyString);
    raiz->Add(resposta, 0, wxLEFT | wxRIGHT, b);
    raiz->Add(new wxStaticLine(&dlg), 0, wxEXPAND | wxALL, b);
    auto* botoes = new wxBoxSizer(wxHORIZONTAL);
    auto* salvar = new wxButton(&dlg, wxID_ANY, tx("Salvar"));
    salvar->SetBackgroundColour(LARANJA);
    salvar->SetForegroundColour(*wxWHITE);
    auto* testar = new wxButton(&dlg, wxID_ANY, tx("Testar"));
    botoes->Add(salvar, 0, wxRIGHT, FromDIP(8));
    botoes->Add(testar, 0, wxRIGHT, FromDIP(8));
    botoes->Add(new wxButton(&dlg, wxID_CANCEL, tx("Cancelar")), 0);
    raiz->Add(botoes, 0, wxLEFT | wxRIGHT | wxBOTTOM, b);

    std::vector<std::string> jeitos;
    auto escolher_jeito = [&]() {
        const int s = jeito->GetSelection();
        const std::string j = s >= 0 && s < (int) jeitos.size() ? jeitos[s] : "";
        const bool nuvem = StudioMarcas::jeito_pela_nuvem(j);
        std::string ajuda;
        if (j == "moonraker") ajuda = "Pela rede local: o Studio fala com o Klipper da impressora (situação ao vivo, horas, pausar e parar).";
        else if (j == "obico") ajuda = "Pela nuvem do Obico: precisa da conta e do plug-in do Obico instalado na impressora.";
        else if (j == "prusaconnect") ajuda = "Pela nuvem da Prusa: a chave vem do Prusa Connect (connect.prusa3d.com > impressora > Configurações).";
        else if (j == "prusalink") ajuda = "Pela rede local: usuário e senha estão na tela da impressora (Configurações > Rede > PrusaLink).";
        else if (j == "crealityprint") ajuda = "Pela rede local, como o Creality Print: manda o arquivo e começa a imprimir.";
        else if (j == "flashforge") ajuda = "Pela rede local (a Flashforge não tem nuvem aberta): manda o arquivo e começa a imprimir.";
        else if (j == "elegoolink") ajuda = "Pela rede local (Elegoo Link): manda o arquivo e começa a imprimir.";
        else if (j == "octoprint") ajuda = "Pela rede local, com o OctoPrint: a chave fica em OctoPrint > Configurações > API.";
        jeito_txt->SetLabel(tx(ajuda));
        jeito_txt->Wrap(FromDIP(460));
        end_rot->SetLabel(tx(nuvem ? "Endereço da nuvem" : "IP"));
        if (j == "prusaconnect" && endereco->IsEmpty()) endereco->SetValue("https://connect.prusa3d.com");
        if (j == "obico" && endereco->IsEmpty()) endereco->SetValue("https://app.obico.io");
        procurar->Show(j == "moonraker");
        const bool usa_chave = j == "prusaconnect" || j == "obico" || j == "octoprint" || j == "moonraker";
        const bool usa_senha = j == "prusalink";
        chave_rot->Show(usa_chave);
        chave->Show(usa_chave);
        usuario_rot->Show(usa_senha);
        usuario->Show(usa_senha);
        senha_rot->Show(usa_senha);
        senha->Show(usa_senha);
        chave->SetHint(tx(j == "moonraker" ? "só se a impressora pedir" : ""));
        dlg.Layout();
        dlg.Fit();
    };
    auto escolher_marca = [&]() {
        const int s = marca->GetSelection();
        if (s < 0) return;
        exemplos->SetLabel(tx("Modelos: " + marcas[s].modelos));
        jeito->Clear();
        jeitos.clear();
        for (size_t i = 0; i < marcas[s].jeitos.size(); ++i) {
            const std::string& j = marcas[s].jeitos[i].first;
            jeitos.push_back(j);
            jeito->Append(tx(StudioMarcas::texto_do_jeito(j) + (i == 0 ? " - recomendado" : "")));
        }
        jeito->SetSelection(0);
        escolher_jeito();
    };
    marca->Bind(wxEVT_CHOICE, [&](wxCommandEvent&) { escolher_marca(); });
    jeito->Bind(wxEVT_CHOICE, [&](wxCommandEvent&) { escolher_jeito(); });
    auto montar = [&]() {
        StudioMarcas::NaRede r;
        const int s = marca->GetSelection(), sj = jeito->GetSelection();
        r.marca = s >= 0 ? marcas[s].nome : "";
        r.jeito = sj >= 0 && sj < (int) jeitos.size() ? jeitos[sj] : "";
        r.endereco = into_u8(endereco->GetValue());
        r.endereco.erase(0, r.endereco.find_first_not_of(" "));
        r.endereco.erase(r.endereco.find_last_not_of(" ") + 1);
        r.chave_api = into_u8(chave->GetValue());
        r.usuario = into_u8(usuario->GetValue());
        r.senha = into_u8(senha->GetValue());
        r.nome = into_u8(nome->GetValue());
        r.modelo = into_u8(modelo->GetValue());
        if (r.nome.empty()) r.nome = r.marca + (r.modelo.empty() ? "" : " " + r.modelo);
        return r;
    };
    procurar->Bind(wxEVT_BUTTON, [&](wxCommandEvent&) {
        wxProgressDialog prog(tx("Procurar na rede"), tx("Procurando impressoras com Klipper nesta rede..."), 254, &dlg, wxPD_APP_MODAL | wxPD_AUTO_HIDE);
        std::atomic<int> feito{0};
        std::atomic<bool> pronto{false};
        std::vector<std::string> achadas;
        std::thread fio([&]() {
            achadas = StudioMarcas::procurar_na_rede([&](int f, int) { feito = f; });
            pronto = true;
        });
        while (!pronto) {
            prog.Update(std::min(253, feito.load()));
            wxMilliSleep(200);
        }
        fio.join();
        prog.Update(254);
        if (achadas.empty()) {
            resposta->SetForegroundColour(VERMELHO);
            resposta->SetLabel(tx("Nenhuma impressora com Klipper respondeu nesta rede. Escreva o IP (está na tela da impressora)."));
        } else if (achadas.size() == 1) {
            endereco->SetValue(tx(achadas[0]));
            resposta->SetForegroundColour(VERDE);
            resposta->SetLabel(tx("Achei em " + achadas[0] + "."));
        } else {
            wxArrayString op;
            for (const auto& a : achadas) op.Add(tx(a));
            wxSingleChoiceDialog esc(&dlg, tx("Achei estas. Qual é a impressora?"), tx("Procurar na rede"), op);
            if (esc.ShowModal() == wxID_OK) endereco->SetValue(esc.GetStringSelection());
        }
        dlg.Layout();
        dlg.Fit();
    });
    testar->Bind(wxEVT_BUTTON, [&](wxCommandEvent&) {
        auto r = montar();
        std::string texto;
        wxBusyCursor ocupado;
        const bool ok = StudioMarcas::testar(r, texto);
        if (ok) endereco->SetValue(tx(r.endereco));
        resposta->SetForegroundColour(ok ? VERDE : VERMELHO);
        resposta->SetLabel(tx(texto));
        resposta->Wrap(FromDIP(460));
        dlg.Layout();
        dlg.Fit();
    });
    salvar->Bind(wxEVT_BUTTON, [&](wxCommandEvent&) {
        auto r = montar();
        if (r.endereco.empty()) {
            resposta->SetForegroundColour(VERMELHO);
            resposta->SetLabel(tx("Escreva o IP da impressora ou use Procurar na rede."));
            dlg.Layout();
            return;
        }
        std::string texto;
        bool ok;
        {
            wxBusyCursor ocupado;
            ok = StudioMarcas::testar(r, texto);
        }
        if (!ok) {
            MessageDialog pergunta(&dlg, tx(texto + "\n\nSalvar mesmo assim? (a impressora pode estar desligada agora)"), tx("Ligar impressora"), wxYES_NO);
            pergunta.SetButtonLabel(wxID_YES, tx("Salvar mesmo assim"));
            pergunta.SetButtonLabel(wxID_NO, tx("Voltar"));
            if (pergunta.ShowModal() != wxID_YES) return;
        }
        StudioMarcas::guardar_na_rede(r);
        dlg.EndModal(wxID_OK);
    });
    escolher_marca();
    dlg.SetSizerAndFit(raiz);
    dlg.CentreOnParent();
    studio_tema_vivo(&dlg);
    dlg.ShowModal();
    StudioMochilaPanel::avisar();
}

void StudioMochilaPanel::encher_impressoras()
{
    if (!m_imp_aviso) return;
    std::string guardada;
    if (AppConfig* cfg = wxGetApp().app_config) guardada = cfg->get("studio_fila_impressora");
    const int antes = m_imp_aviso->GetSelection();
    if (antes > 0 && antes < (int) m_imp_ids.size()) guardada = m_imp_ids[antes];
    m_imp_aviso->Clear();
    m_imp_ids.clear();
    m_imp_aviso->Append(tx("Escolha a impressora"));
    m_imp_ids.push_back("");
    int sel = 0;
    for (MachineObject* obj : impressoras_deste_computador()) {
        m_imp_aviso->Append(tx(nome_da_impressora(obj)));
        m_imp_ids.push_back(obj->get_dev_id());
        if (obj->get_dev_id() == guardada) sel = (int) m_imp_ids.size() - 1;
    }
    for (const auto& m : StudioMarcas::impressoras()) {
        if (!m.ao_vivo) continue;
        m_imp_aviso->Append(tx(m.nome + " (" + m.marca + ")"));
        m_imp_ids.push_back(m.chave);
        if (m.chave == guardada) sel = (int) m_imp_ids.size() - 1;
    }
    if (m_imp_ids.size() == 1) m_imp_aviso->SetString(0, tx("Nenhuma impressora deste computador"));
    m_imp_aviso->SetSelection(sel);
}

int StudioMochilaPanel::posicao(const std::string& id) const
{
    for (int i = 0; i < (int) m_itens.size(); ++i)
        if (m_itens[i].id == id) return i;
    return -1;
}

// 1.12.15: quantas placas diferentes o grupo tem (1 = cópias da mesma placa)
int StudioMochilaPanel::placas_do_grupo(const std::string& grupo) const
{
    if (grupo.empty()) return 1;
    std::set<int> p;
    for (const auto& x : m_itens)
        if (x.grupo == grupo) p.insert(x.placa);
    return std::max(1, (int) p.size());
}

// 1.12.10: as cópias do mesmo grupo viram uma unidade só (na ordem em que a primeira aparece).
std::vector<std::vector<int>> StudioMochilaPanel::unidades() const
{
    std::vector<std::vector<int>> v;
    std::map<std::string, int> onde;
    for (int i = 0; i < (int) m_itens.size(); ++i) {
        const std::string& g = m_itens[i].grupo;
        if (g.empty()) { v.push_back({i}); continue; }
        auto it = onde.find(g);
        if (it == onde.end()) { onde[g] = (int) v.size(); v.push_back({i}); }
        else v[it->second].push_back(i);
    }
    return v;
}

int StudioMochilaPanel::unidade_de(const std::string& id) const
{
    const auto us = unidades();
    for (int u = 0; u < (int) us.size(); ++u) {
        const Item& primeiro = m_itens[us[u].front()];
        if (us[u].size() > 1 && id == "G:" + primeiro.grupo) return u;
        for (int i : us[u])
            if (m_itens[i].id == id) return u;
    }
    return -1;
}

namespace {

// O texto da situação de uma cópia que foi pela Fila da Farm.
std::string situacao_da_farm(const StudioMochilaPanel::Item& it)
{
    const std::string& e = it.farm_estado;
    if (e == "imprimindo") return "Imprimindo - " + std::to_string(std::max(0, std::min(100, it.farm_pct))) + "%";
    if (e == "separada" || e == "subindo") return "Indo para a impressora";
    if (e == "espera" || e.empty()) return it.farm_msg.rfind("Esperando", 0) == 0 ? "Esperando na Farm" : "Na Fila da Farm";
    return e;
}

} // namespace

void StudioMochilaPanel::encher_fila(bool forcar)
{
    m_itens = ler();
    std::string assinatura;
    for (const auto& it : m_itens) assinatura += it.id + "|";
    for (const auto& g : m_abertos) assinatura += "A:" + g + "|";
    if (posicao(m_escolhido) < 0 && unidade_de(m_escolhido) < 0) m_escolhido = m_itens.empty() ? "" : m_itens.front().id;

    if (forcar || assinatura != m_assinatura) {
        m_assinatura = assinatura;
        m_lista->Freeze();
        m_lista_sizer->Clear(true);
        m_linhas.clear();
        const auto us = unidades();

        // Um cartão: item solto (it) ou o cabeçalho do grupo (grupo com as cópias)
        auto cartao_da_fila = [this](const Item& it, int copias) {
            Linha ln;
            ln.id = copias > 1 ? "G:" + it.grupo : it.id;
            ln.painel = new wxPanel(m_lista, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_SIMPLE);
            auto* s = new wxBoxSizer(wxHORIZONTAL);
            if (copias > 1) {
                auto* seta = new wxStaticText(ln.painel, wxID_ANY, wxString::FromUTF8(m_abertos.count(it.grupo) ? "▾" : "▸"));
                seta->SetFont(seta->GetFont().Scaled(1.3f));
                seta->SetCursor(wxCursor(wxCURSOR_HAND));
                const std::string g = it.grupo;
                seta->Bind(wxEVT_LEFT_DOWN, [this, g](wxMouseEvent&) {
                    if (m_abertos.count(g)) m_abertos.erase(g); else m_abertos.insert(g);
                    CallAfter([this]() { encher_fila(true); });
                });
                s->Add(seta, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(6));
            }
            s->Add(new wxStaticBitmap(ln.painel, wxID_ANY, miniatura(it.png, FromDIP(52))), 0, wxALL, FromDIP(6));
            auto* txt = new wxBoxSizer(wxVERTICAL);
            // 1.12.15: grupo com várias placas mostra "5 placas" (e "× 2" quando há cópias de cada)
            const int n_placas = copias > 1 ? placas_do_grupo(it.grupo) : 1;
            const int por_placa = n_placas > 1 ? std::max(1, copias / n_placas) : copias;
            auto* nome = new wxStaticText(ln.painel, wxID_ANY, tx(it.nome + (n_placas > 1 ? " - " + std::to_string(n_placas) + " placas"
                                                                                           : it.nome_placa.empty() ? " - Placa " + std::to_string(it.placa) : " - " + it.nome_placa) +
                                                                  (por_placa > 1 ? "  × " + std::to_string(por_placa) : "")));
            nome->SetFont(nome->GetFont().Bold());
            txt->Add(nome);
            std::string l2;
            if (!it.modelo_id.empty()) l2 += nome_do_modelo(it.modelo_id);
            if (n_placas > 1) {
                int t = 0; double g = 0;
                for (const auto& x : m_itens) if (x.grupo == it.grupo) { t += x.tempo_s; g += x.gramas; }
                if (t > 0) l2 += (l2.empty() ? "" : " - ") + tempo_na_tela(t) + " no total";
                if (g > 0) l2 += (l2.empty() ? "" : " - ") + gramas_na_tela(g);
            } else {
                if (it.tempo_s > 0) l2 += (l2.empty() ? "" : " - ") + tempo_na_tela(it.tempo_s) + (copias > 1 ? " cada" : "");
                if (it.gramas > 0) l2 += (l2.empty() ? "" : " - ") + gramas_na_tela(it.gramas) + (copias > 1 ? " cada" : "");
            }
            if (it.lote_portal > 0) l2 += (l2.empty() ? "" : " - ") + std::string("pelo portal");
            if (l2.empty()) l2 = "Entrou em " + it.criado_em;
            auto* linha2 = new wxStaticText(ln.painel, wxID_ANY, tx(l2));
            linha2->SetForegroundColour(CINZA);
            txt->Add(linha2, 0, wxTOP, FromDIP(2));
            auto* cores = new wxBoxSizer(wxHORIZONTAL);
            for (const auto& f : it.filamentos) {
                auto* c = new wxPanel(ln.painel, wxID_ANY, wxDefaultPosition, wxSize(FromDIP(12), FromDIP(12)));
                c->SetBackgroundColour(cor_wx(f.cor));
                c->SetToolTip(tx(f.tipo + " " + f.cor));
                cores->Add(c, 0, wxRIGHT, FromDIP(3));
            }
            txt->Add(cores, 0, wxTOP, FromDIP(4));
            ln.barra = new wxGauge(ln.painel, wxID_ANY, 100, wxDefaultPosition, wxSize(-1, FromDIP(5)));
            txt->Add(ln.barra, 0, wxEXPAND | wxTOP, FromDIP(4));
            s->Add(txt, 1, wxALIGN_CENTER_VERTICAL | wxTOP | wxBOTTOM, FromDIP(6));
            auto* dir = new wxBoxSizer(wxVERTICAL);
            ln.situacao = new wxStaticText(ln.painel, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, wxALIGN_RIGHT);
            ln.situacao->SetFont(ln.situacao->GetFont().Bold());
            dir->Add(ln.situacao, 0, wxALIGN_RIGHT);
            ln.impressora = new wxStaticText(ln.painel, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, wxALIGN_RIGHT);
            ln.impressora->SetForegroundColour(CINZA);
            dir->Add(ln.impressora, 0, wxALIGN_RIGHT | wxTOP, FromDIP(2));
            ln.mandar = new wxButton(ln.painel, wxID_ANY, tx("Mandar"), wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
            ln.mandar->SetBackgroundColour(LARANJA);
            ln.mandar->SetForegroundColour(*wxWHITE);
            const std::string id = ln.id;
            ln.mandar->Bind(wxEVT_BUTTON, [this, id](wxCommandEvent&) {
                // No grupo, manda a próxima cópia que está na fila
                if (id.rfind("G:", 0) == 0) {
                    const std::string g = id.substr(2);
                    for (const auto& x : m_itens)
                        if (x.grupo == g && (x.situacao.empty() || x.situacao == "erro")) { mandar(x.id); return; }
                    return;
                }
                mandar(id);
            });
            dir->Add(ln.mandar, 0, wxALIGN_RIGHT | wxTOP, FromDIP(4));
            s->Add(dir, 0, wxALIGN_CENTER_VERTICAL | wxALL, FromDIP(8));
            ln.painel->SetSizer(s);
            ligar_arrasto(ln.painel, id);
            m_lista_sizer->Add(ln.painel, 0, wxEXPAND | wxALL, FromDIP(4));
            m_linhas.push_back(ln);
        };

        // A linha de uma cópia dentro do grupo aberto: pequena, com a impressora e a situação
        auto linha_da_copia = [this](const Item& it, int n) {
            // 1.12.15: no grupo de placas, a linha diz a placa (e a cópia, quando há mais de uma de cada)
            std::string rotulo = "Peça " + std::to_string(n);
            if (placas_do_grupo(it.grupo) > 1) {
                int copia = 0, total = 0;
                for (const auto& x : m_itens)
                    if (x.grupo == it.grupo && x.placa == it.placa) { ++total; if (x.id == it.id) copia = total; }
                rotulo = "Placa " + std::to_string(it.placa) + (it.nome_placa.empty() ? "" : " - " + it.nome_placa) +
                         (total > 1 ? " - cópia " + std::to_string(copia) : "");
            }
            Linha ln;
            ln.id = it.id;
            ln.copia = true;
            ln.painel = new wxPanel(m_lista, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE);
            ln.painel->SetBackgroundColour(wxColour(250, 250, 250));
            auto* s = new wxBoxSizer(wxHORIZONTAL);
            auto* rot = new wxStaticText(ln.painel, wxID_ANY, tx(rotulo));
            rot->SetFont(rot->GetFont().Bold());
            s->Add(rot, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(48));
            ln.impressora = new wxStaticText(ln.painel, wxID_ANY, wxEmptyString);
            ln.impressora->SetForegroundColour(CINZA);
            s->Add(ln.impressora, 1, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(14));
            ln.barra = new wxGauge(ln.painel, wxID_ANY, 100, wxDefaultPosition, wxSize(FromDIP(80), FromDIP(5)));
            s->Add(ln.barra, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(8));
            ln.situacao = new wxStaticText(ln.painel, wxID_ANY, wxEmptyString);
            ln.situacao->SetFont(ln.situacao->GetFont().Bold());
            s->Add(ln.situacao, 0, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT, FromDIP(8));
            ln.mandar = new wxButton(ln.painel, wxID_ANY, tx("Mandar"), wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
            const std::string id = it.id;
            ln.mandar->Bind(wxEVT_BUTTON, [this, id](wxCommandEvent&) { mandar(id); });
            s->Add(ln.mandar, 0, wxALIGN_CENTER_VERTICAL | wxALL, FromDIP(4));
            ln.painel->SetSizer(s);
            clique_no_cartao(ln.painel, [this, id]() { escolher(id); });
            m_lista_sizer->Add(ln.painel, 0, wxEXPAND | wxLEFT | wxRIGHT, FromDIP(4));
            m_linhas.push_back(ln);
        };

        for (const auto& u : us) {
            const Item& primeiro = m_itens[u.front()];
            cartao_da_fila(primeiro, (int) u.size());
            if (u.size() > 1 && m_abertos.count(primeiro.grupo)) {
                int n = 0;
                for (int i : u) linha_da_copia(m_itens[i], ++n);
            }
        }
        if (m_itens.empty()) {
            auto* vazia = new wxStaticText(m_lista, wxID_ANY, tx("A fila está vazia. Fatie uma placa e use Imprimir como Mochileiro > "
                                                                  "Pôr na fila deste computador, ou + Pôr arquivo."));
            vazia->SetForegroundColour(CINZA);
            vazia->Wrap(FromDIP(500));
            m_lista_sizer->Add(vazia, 0, wxALL, FromDIP(12));
        }
        m_lista->FitInside();
        m_lista->Layout();
        m_lista->Thaw();
    }
    atualizar_linhas();
}

// 1.12.10 (Hugo, 18/12/2026: "arrastar para mudar a ordem"): segurar o cartão e soltar em cima de outro muda a ordem;
// soltar no mesmo cartão é um toque (escolhe a linha).
void StudioMochilaPanel::ligar_arrasto(wxWindow* w, const std::string& id)
{
    if (!w) return;
    if (!dynamic_cast<wxButton*>(w)) {
        w->Bind(wxEVT_LEFT_DOWN, [this, id](wxMouseEvent& e) { m_arrastando = id; e.Skip(); });
        w->Bind(wxEVT_MOTION, [this, w](wxMouseEvent& e) {
            if (e.Dragging() && !m_arrastando.empty()) w->SetCursor(wxCursor(wxCURSOR_SIZENS));
            e.Skip();
        });
        w->Bind(wxEVT_LEFT_UP, [this, id, w](wxMouseEvent& e) {
            w->SetCursor(wxNullCursor);
            const std::string de = m_arrastando;
            m_arrastando.clear();
            // Em qual cartão soltou
            std::string para;
            wxWindow* sob = wxFindWindowAtPoint(wxGetMousePosition());
            while (sob && para.empty()) {
                for (const auto& ln : m_linhas)
                    if (ln.painel == sob) { para = ln.id; break; }
                sob = sob->GetParent();
                if (sob == m_lista) break;
            }
            if (!de.empty() && !para.empty() && para != de) {
                const int u_de = unidade_de(de), u_para = unidade_de(para);
                if (u_de >= 0 && u_para >= 0 && u_de != u_para) {
                    CallAfter([this, u_de, u_para]() { mover_unidade(u_de, u_para); });
                    return;
                }
            }
            CallAfter([this, id]() { escolher(id); });
            e.Skip();
        });
    }
    for (wxWindow* f : w->GetChildren()) ligar_arrasto(f, id);
}

// Leva a unidade (item ou grupo) "de" para o lugar da unidade "para", e grava a ordem nova.
void StudioMochilaPanel::mover_unidade(int de, int para)
{
    auto us = unidades();
    if (de < 0 || para < 0 || de >= (int) us.size() || para >= (int) us.size() || de == para) return;
    std::vector<std::string> ordem;   // ids na ordem nova
    auto u = us[de];
    us.erase(us.begin() + de);
    us.insert(us.begin() + para, u);
    for (const auto& x : us)
        for (int i : x) ordem.push_back(m_itens[i].id);
    auto itens = ler();
    std::vector<Item> nova;
    for (const auto& id : ordem)
        for (const auto& x : itens)
            if (x.id == id) { nova.push_back(x); break; }
    for (const auto& x : itens)   // o que entrou na fila enquanto isso vai para o fim
        if (std::find(ordem.begin(), ordem.end(), x.id) == ordem.end()) nova.push_back(x);
    gravar(nova);
    encher_fila(true);
}

// Situação de cada cartão (sem remontar), a cada 3 s. Também percebe quando a impressão terminou.
void StudioMochilaPanel::atualizar_linhas()
{
    bool mudou = false;
    int na_fila = 0, imprimindo = 0, mandadas = 0;
    for (auto& it : m_itens) {
        MachineObject* obj = impressora(it.impressora_id);
        StudioMarcas::Impressora mc;
        if (it.situacao == "farm") {
            // A Farm diz pela consulta ao portal (consultar_farm)
        } else if ((it.situacao == "imprimindo") && marca_da_chave(it.impressora_id, mc) && mc.ao_vivo) {
            if (mc.situacao == "imprimindo" || mc.situacao == "pausada") {
                vistos_imprimindo().insert(it.id);
            } else if (mc.situacao != "desligada" && vistos_imprimindo().count(it.id)) {
                it.situacao    = mc.situacao == "erro" ? "erro" : "terminou";
                it.confirmada  = it.situacao != "terminou";
                it.erro        = mc.situacao == "erro" ? "A impressora parou com erro ou foi parada." : "";
                it.terminou_em = agora_na_tela();
                vistos_imprimindo().erase(it.id);
                mudou = true;
            }
        } else if (it.situacao == "imprimindo" || it.situacao == "mandando") {
            // 1.12.27 (Hugo, 29/12/2026: "já terminou e a barra nada"): o Studio guardava só na memória quem viu imprimindo,
            // e depois de reabrir a linha ficava em Imprimindo para sempre. Agora a impressora parada em FINISH/FAILED por
            // 2 minutos também fecha a linha (os 2 minutos cobrem o começo do envio, quando ainda mostra a impressão anterior).
            static std::map<std::string, wxLongLong> parada_desde;
            const bool parada_fim = obj && obj->is_online() && !obj->is_in_printing() &&
                                    (obj->print_status == "FINISH" || obj->print_status == "FAILED");
            if (!parada_fim) parada_desde.erase(it.id);
            else if (!parada_desde.count(it.id)) parada_desde[it.id] = wxGetLocalTimeMillis();
            const bool parada_ha_tempo = parada_fim && it.situacao == "imprimindo" && wxGetLocalTimeMillis() - parada_desde[it.id] > 120000;
            if (obj && obj->is_in_printing()) {
                vistos_imprimindo().insert(it.id);
                if (it.situacao == "mandando") { it.situacao = "imprimindo"; mudou = true; }
            } else if (obj && obj->is_online() && (vistos_imprimindo().count(it.id) || parada_ha_tempo)) {
                parada_desde.erase(it.id);
                it.situacao    = obj->print_status == "FAILED" ? "erro" : "terminou";
                it.confirmada  = it.situacao != "terminou";
                it.erro        = obj->print_status == "FAILED" ? "A impressora parou com erro ou foi parada." : "";
                it.terminou_em = agora_na_tela();
                vistos_imprimindo().erase(it.id);
                mudou = true;
            }
        }
        if (it.situacao.empty()) ++na_fila;
        else if (it.situacao == "imprimindo" || it.situacao == "mandando" || it.situacao == "farm") ++imprimindo;
        else ++mandadas;
    }
    if (mudou) {
        // Grava só a situação nova por cima do arquivo (outra parte pode ter mudado a fila)
        auto itens = ler();
        for (auto& x : itens)
            for (const auto& it : m_itens)
                if (x.id == it.id) { x.situacao = it.situacao; x.erro = it.erro; x.terminou_em = it.terminou_em; x.confirmada = it.confirmada; }
        gravar(itens);
    }
    // 1.12.27 (Hugo, 29/12/2026: a barra parava em 0%): a nuvem da Bambu só manda o andamento da impressora escolhida
    // ou das assinadas. Assina todas as impressoras Bambu que têm placa desta fila imprimindo, ao mudar a lista e a cada minuto.
    {
        static std::vector<std::string> assinadas;
        static wxLongLong quando = 0;
        std::vector<std::string> lista;
        for (const auto& it : m_itens)
            if ((it.situacao == "imprimindo" || it.situacao == "mandando") && impressora(it.impressora_id) &&
                std::find(lista.begin(), lista.end(), it.impressora_id) == lista.end())
                lista.push_back(it.impressora_id);
        std::sort(lista.begin(), lista.end());
        const wxLongLong agora = wxGetLocalTimeMillis();
        if (!lista.empty() && (lista != assinadas || agora - quando > 60000))
            if (DeviceManager* dev = wxGetApp().getDeviceManager()) {
                dev->subscribe_device_list(lista);
                assinadas = lista;
                quando    = agora;
            }
    }
    std::string r = std::to_string(na_fila) + " na fila";
    if (imprimindo) r += " - " + std::to_string(imprimindo) + " imprimindo ou na Farm";
    if (mandadas) r += " - " + std::to_string(mandadas) + " já mandadas";
    m_resumo->SetLabel(tx(r));
    if (IsShownOnScreen()) consultar_farm();

    // Situação, cor e % de um item
    auto situacao_do_item = [this](int i, std::string& sit, wxColour& cor, int& pct) {
        const Item& it = m_itens[i];
        MachineObject* obj = impressora(it.impressora_id);
        cor = CINZA;
        pct = -1;
        if (it.situacao.empty()) { sit = "Na fila"; cor = LARANJA; }
        else if (it.situacao == "mandando") { sit = "Mandando..."; cor = AZUL; }
        else if (it.situacao == "farm") {
            sit = situacao_da_farm(it);
            cor = it.farm_estado == "imprimindo" ? VERDE : it.farm_estado == "espera" || it.farm_estado.empty() ? wxColour(170, 120, 0) : AZUL;
            if (it.farm_estado == "imprimindo") pct = it.farm_pct;
        } else if (it.situacao == "imprimindo") {
            StudioMarcas::Impressora mc;
            const bool marca = marca_da_chave(it.impressora_id, mc);
            pct = obj ? obj->mc_print_percent : marca ? int(mc.progresso) : 0;
            const bool pausada = (obj && obj->is_in_printing_pause()) || (marca && mc.situacao == "pausada");
            sit = std::string(pausada ? "Pausada" : "Imprimindo") + (pct > 0 ? " - " + std::to_string(pct) + "%" : "");
            cor = VERDE;
        } else if (it.situacao == "erro") { sit = "Com erro"; cor = VERMELHO; }
        else if (it.situacao == "enviada") { sit = it.impressora_id.rfind("PORT:", 0) == 0 ? "Na Fila da Farm" : "Mandada"; cor = AZUL; }
        else {
            const std::string hora = it.terminou_em.empty() ? "" : " " + it.terminou_em.substr(it.terminou_em.size() > 5 ? it.terminou_em.size() - 5 : 0);
            // 1.12.27: terminou = barra cheia; espera o ✓ Está ok e aí fica Concluída
            sit = it.confirmada ? "Concluída" + hora : "Terminou" + hora + " - tire a peça";
            cor = it.confirmada ? VERDE : LARANJA;
            pct = 100;
        }
    };

    for (auto& ln : m_linhas) {
        if (ln.id.rfind("G:", 0) == 0) {
            // Cabeçalho do grupo: quantas feitas, imprimindo, esperando e na fila
            const std::string g = ln.id.substr(2);
            int total = 0, feitas = 0, impr = 0, fila = 0, erros = 0, esperando = 0;
            for (const auto& x : m_itens) {
                if (x.grupo != g) continue;
                ++total;
                if (x.situacao == "terminou") ++feitas;
                else if (x.situacao.empty()) ++fila;
                else if (x.situacao == "erro") ++erros;
                else if (x.situacao == "farm" && (x.farm_estado == "espera" || x.farm_estado.empty())) ++esperando;
                else ++impr;
            }
            ln.situacao->SetLabel(tx(std::to_string(feitas) + " de " + std::to_string(total) + " feitas"));
            ln.situacao->SetForegroundColour(feitas == total ? VERDE : LARANJA);
            std::string resumo;
            auto soma = [&resumo](int n, const char* t) { if (n) resumo += (resumo.empty() ? "" : " - ") + std::to_string(n) + " " + t; };
            soma(impr, "imprimindo");
            soma(esperando, "esperando na Farm");
            soma(fila, "na fila");
            soma(erros, "com erro");
            ln.impressora->SetLabel(tx(resumo));
            ln.barra->Show(true);
            ln.barra->SetValue(total ? feitas * 100 / total : 0);
            ln.mandar->Show(fila > 0 || erros > 0);
            ln.mandar->SetLabel(tx("Mandar a próxima"));
        } else {
            const int i = posicao(ln.id);
            if (i < 0) continue;
            const Item& it = m_itens[i];
            std::string sit;
            wxColour cor;
            int pct;
            situacao_do_item(i, sit, cor, pct);
            ln.situacao->SetLabel(tx(sit));
            ln.situacao->SetForegroundColour(cor);
            ln.impressora->SetLabel(tx(it.impressora_nome.empty() ? "" : "em " + it.impressora_nome));
            ln.barra->Show(pct >= 0);
            if (pct >= 0) ln.barra->SetValue(std::max(0, std::min(100, pct)));
            ln.mandar->Show(it.situacao.empty() || it.situacao == "erro" || it.situacao == "terminou" || it.situacao == "enviada");
            ln.mandar->SetLabel(tx(it.situacao.empty() ? "Mandar" : (it.situacao == "terminou" && !it.confirmada) ? "✓ Está ok" : "Mandar de novo"));
        }
        // 1.12.27 (Hugo, 29/12/2026): no tema escuro o creme da escolhida e o cinza das cópias viravam a mesma cor;
        // a escolhida agora tem um laranja escuro próprio, e não se sabia em que placa se estava
        const wxColour escolhida = GUI_App::dark_mode() ? wxColour(0x6B, 0x3D, 0x18) : wxColour(255, 228, 200);
        ln.painel->SetBackgroundColour(ln.id == m_escolhido ? escolhida : ln.copia ? studio_fundo(wxColour(250, 250, 250)) : wxNullColour);
        ln.painel->Layout();
        ln.painel->Refresh();
    }
}

// 1.12.10: o que foi pela Fila da Farm pergunta ao portal a situação de cada mesa (de 15 em 15 s com a aba aberta, de
// minuto em minuto fechada).
void StudioMochilaPanel::consultar_farm()
{
    const long long agora = (long long) std::time(nullptr);
    if (m_farm_pedindo || agora - m_farm_quando < (IsShownOnScreen() ? 15 : 60)) return;
    std::string tarefas;
    for (const auto& it : m_itens)
        if (it.situacao == "farm" && it.tarefa_portal > 0) tarefas += (tarefas.empty() ? "" : ",") + std::to_string(it.tarefa_portal);
    if (tarefas.empty()) return;
    m_farm_quando  = agora;
    m_farm_pedindo = true;
    wxWeakRef<StudioMochilaPanel> eu(this);
    wxGetApp().studio_situacao_da_farm("", tarefas, [eu](bool ok, std::string corpo) {
        if (!eu) return;
        eu->m_farm_pedindo = false;
        if (!ok) return;
        json j = json::parse(corpo, nullptr, false);
        if (!j.is_object() || !j.contains("tarefas") || !j["tarefas"].is_array()) return;
        auto itens = ler();
        bool mudou = false;
        for (const auto& t : j["tarefas"]) {
            if (!t.is_object()) continue;
            const int tid = t.value("id", 0);
            for (auto& x : itens) {
                if (x.tarefa_portal != tid || x.situacao != "farm") continue;
                const std::string e = texto(t, "estado"), msg = texto(t, "mensagem"), imp = texto(t, "impressora");
                const int pct = t.value("progresso", 0);
                if (e != x.farm_estado || msg != x.farm_msg || pct != x.farm_pct || (!imp.empty() && imp != x.impressora_nome)) mudou = true;
                x.farm_estado = e;
                x.farm_msg    = msg;
                x.farm_pct    = pct;
                if (!imp.empty()) x.impressora_nome = imp;
                if (e == "terminou" || e == "concluida") {
                    x.situacao    = "terminou";
                    x.terminou_em = agora_na_tela();
                    mudou         = true;
                } else if (e == "falhou" || e == "erro" || e == "cancelada") {
                    x.situacao    = "erro";
                    x.erro        = msg.empty() ? (e == "cancelada" ? "A mesa foi cancelada na Fila da Farm." : "A impressão falhou na Farm.") : msg;
                    x.terminou_em = agora_na_tela();
                    mudou         = true;
                }
            }
        }
        if (mudou) {
            gravar(itens);
            eu->encher_fila();
            eu->mostrar_detalhes();
        }
    });
}

void StudioMochilaPanel::escolher(const std::string& id)
{
    m_escolhido = id;
    atualizar_linhas();
    mostrar_detalhes();
}

void StudioMochilaPanel::mostrar_detalhes()
{
    if (!m_det) return;
    // 1.12.10 (Hugo, 19/12/2026: "não consigo ler a mensagem"): os textos quebram na largura do painel
    const int largura_info = std::max(FromDIP(260), m_det->GetClientSize().x - FromDIP(24));
    const int largura_vivo = std::max(FromDIP(200), m_det->GetClientSize().x - FromDIP(190));
    auto pronto = [this, largura_info, largura_vivo]() {
        m_det_info->Wrap(largura_info);
        m_det_vivo->Wrap(largura_vivo);
        m_det->Layout();
    };
    m_det_mandar->Show(false);
    m_det_portal->Show(false);
    m_det_pausar->Show(false);
    m_det_parar->Show(false);
    m_det_dispositivo->Show(false);
    m_det_barra->Show(false);

    // O grupo de cópias
    if (m_escolhido.rfind("G:", 0) == 0) {
        const std::string g = m_escolhido.substr(2);
        std::vector<const Item*> copias;
        for (const auto& x : m_itens)
            if (x.grupo == g) copias.push_back(&x);
        if (copias.empty()) { m_escolhido.clear(); mostrar_detalhes(); return; }
        const Item& p = *copias.front();
        const int n_placas = placas_do_grupo(g);
        m_det_titulo->SetLabel(tx(n_placas > 1 ? p.nome + " - " + std::to_string(n_placas) + " placas"
                                               : p.nome + " - Placa " + std::to_string(p.placa) + "  × " + std::to_string(copias.size())));
        if (m_det_foto_de != p.id) { m_det_foto->SetBitmap(miniatura(p.png, FromDIP(150))); m_det_foto_de = p.id; }
        int feitas = 0, impr = 0, fila = 0, erros = 0, esperando = 0, falta_s = 0;
        std::string recados;
        for (const Item* x : copias) {
            if (x->situacao == "terminou") ++feitas;
            else if (x->situacao.empty()) { ++fila; falta_s += x->tempo_s; }
            else if (x->situacao == "erro") ++erros;
            else if (x->situacao == "farm" && (x->farm_estado == "espera" || x->farm_estado.empty())) {
                ++esperando;
                falta_s += x->tempo_s;
                if (!x->farm_msg.empty() && recados.find(x->farm_msg) == std::string::npos) recados += x->farm_msg + "\n";
            } else ++impr;
        }
        m_det_situacao->SetLabel(tx(std::to_string(feitas) + " de " + std::to_string(copias.size()) + " feitas"));
        m_det_situacao->SetForegroundColour(feitas == (int) copias.size() ? VERDE : LARANJA);
        m_det_barra->SetValue(int(feitas * 100 / copias.size()));
        m_det_barra->Show();
        std::string vivo = std::to_string(impr) + " imprimindo - " + std::to_string(esperando) + " esperando na Farm - " +
                           std::to_string(fila) + " na fila" + (erros ? " - " + std::to_string(erros) + " com erro" : "") + "\n";
        if (falta_s > 0) vivo += "Ainda faltam " + tempo_na_tela(falta_s) + " de impressão (somando as que não começaram)\n";
        if (!recados.empty()) vivo += "\n" + recados;
        m_det_vivo->SetLabel(tx(vivo));
        std::string info;
        if (!p.modelo_id.empty()) info += "Fatiado para: " + nome_do_modelo(p.modelo_id) + "\n";
        if (n_placas > 1) {
            int t = 0; double gr = 0;
            for (const Item* x : copias) { t += x->tempo_s; gr += x->gramas; }
            if (t > 0) info += "As " + std::to_string(copias.size()) + " mesas: " + tempo_na_tela(t) + (gr > 0 ? " - " + gramas_na_tela(gr) : "") + "\n";
        } else {
            if (p.tempo_s > 0) info += "Cada peça: " + tempo_na_tela(p.tempo_s) + (p.gramas > 0 ? " - " + gramas_na_tela(p.gramas) : "") + "\n";
            if (p.gramas > 0) info += "Filamento no total: " + gramas_na_tela(p.gramas * copias.size()) + "\n";
        }
        if (p.lote_portal > 0) info += "Pelo portal, numa ordem só da Fila da Farm\n";
        info += "Entrou na fila em " + p.criado_em + "\n\n";
        int n = 0;
        for (const Item* x : copias) {
            ++n;
            std::string sit = x->situacao.empty() ? "na fila" : x->situacao == "farm" ? situacao_da_farm(*x)
                            : x->situacao == "terminou" ? "feita" : x->situacao == "erro" ? "com erro" : x->situacao;
            info += (n_placas > 1 ? "Placa " + std::to_string(x->placa) : "Peça " + std::to_string(n)) + ": " + sit +
                    (x->impressora_nome.empty() ? "" : " - " + x->impressora_nome) + "\n";
        }
        m_det_info->SetLabel(tx(info));
        if (fila > 0 || erros > 0) {
            m_det_mandar->SetLabel(tx("Mandar a próxima"));
            m_det_mandar->Show();
        }
        pronto();
        return;
    }

    const int i = posicao(m_escolhido);
    if (i < 0) {
        m_det_titulo->SetLabel(tx("Detalhes"));
        m_det_situacao->SetLabel(wxEmptyString);
        m_det_vivo->SetLabel(wxEmptyString);
        m_det_info->SetLabel(tx("Toque numa linha da fila."));
        if (!m_det_foto_de.empty()) { m_det_foto->SetBitmap(miniatura("", FromDIP(150))); m_det_foto_de.clear(); }
        pronto();
        return;
    }
    const Item& it = m_itens[i];
    m_det_titulo->SetLabel(tx(it.nome_placa.empty() ? it.nome + " - Placa " + std::to_string(it.placa) : it.nome + " - " + it.nome_placa));
    if (m_det_foto_de != it.id) {
        m_det_foto->SetBitmap(miniatura(it.png, FromDIP(150)));
        m_det_foto_de = it.id;
    }
    MachineObject* obj = impressora(it.impressora_id);

    // O que é o arquivo
    std::string info;
    if (!it.modelo_id.empty()) info += "Fatiado para: " + nome_do_modelo(it.modelo_id) + "\n";
    if (!it.bico.empty()) info += "Bico: " + it.bico + " mm\n";
    if (it.tempo_s > 0) info += "Tempo previsto: " + tempo_na_tela(it.tempo_s) + "\n";
    if (it.gramas > 0) info += "Filamento: " + gramas_na_tela(it.gramas) + "\n";
    for (const auto& f : it.filamentos)
        info += "  Cor " + std::to_string(f.id) + ": " + f.tipo + " " + f.cor + (f.gramas > 0 ? " - " + gramas_na_tela(f.gramas) : "") + "\n";
    info += "Entrou na fila em " + it.criado_em + "\n";
    if (!it.impressora_nome.empty()) {
        info += "Impressora: " + it.impressora_nome;
        const std::string h = StudioHoras::texto(it.impressora_id);
        if (!h.empty()) info += " (" + h + ")";
        info += "\n";
    }
    if (!it.mandado_em.empty()) info += (it.lote_portal > 0 ? "Foi para a Fila da Farm em " : "Mandada em ") + it.mandado_em + "\n";
    if (!it.terminou_em.empty()) info += (it.situacao == "erro" ? "Parou em " : "Terminou em ") + it.terminou_em + "\n";
    if (!it.erro.empty()) info += "Erro: " + it.erro + "\n";
    m_det_info->SetLabel(tx(info));

    // Ao vivo
    std::string sit, vivo;
    if (it.situacao.empty()) {
        sit = "Na fila";
        m_det_situacao->SetForegroundColour(LARANJA);
        m_det_mandar->SetLabel(tx("Mandar para a impressora"));
        m_det_mandar->Show();
    } else if (it.situacao == "farm") {
        // 1.12.10: a situação da mesa na Farm, igual ao portal
        sit = situacao_da_farm(it);
        const bool esperando = it.farm_estado == "espera" || it.farm_estado.empty();
        m_det_situacao->SetForegroundColour(esperando ? wxColour(170, 120, 0) : it.farm_estado == "imprimindo" ? VERDE : AZUL);
        if (it.farm_estado == "imprimindo") {
            m_det_barra->SetValue(std::max(0, std::min(100, it.farm_pct)));
            m_det_barra->Show();
        }
        vivo = it.farm_msg.empty() ? (esperando ? "Na Fila da Farm, esperando a vez." : "") : it.farm_msg;
        if (esperando && it.farm_msg.find("limpar") != std::string::npos)
            vivo += "\n\nTire a peça que ficou na impressora e confirme a mesa limpa (na impressora ou na Fila da Farm do portal): "
                    "aí a Farm manda esta.";
        if (it.lote_portal > 0) vivo += "\n\nOrdem " + std::to_string(it.lote_portal) + " na Fila da Farm.";
    } else if ((it.situacao == "imprimindo" || it.situacao == "mandando") && obj) {
        const int pct = std::max(0, std::min(100, obj->mc_print_percent));
        sit = it.situacao == "mandando" ? "Mandando..." : std::string(obj->is_in_printing_pause() ? "Pausada" : "Imprimindo") + (pct > 0 ? " - " + std::to_string(pct) + "%" : "");
        m_det_situacao->SetForegroundColour(VERDE);
        m_det_barra->SetValue(pct);
        m_det_barra->Show();
        if (obj->total_layers > 0) vivo += "Camada " + std::to_string(obj->curr_layer) + " de " + std::to_string(obj->total_layers) + "\n";
        if (obj->mc_left_time > 0)
            vivo += "Faltam " + tempo_na_tela(obj->mc_left_time) + " - termina por volta de " + hora_daqui_a(obj->mc_left_time) + "\n";
        int bico = 0;
        if (obj->GetExtderSystem()) bico = obj->GetExtderSystem()->GetNozzleTempCurrent(0);
        const float mesa = obj->GetBed() ? obj->GetBed()->GetBedTemp() : 0.f;
        vivo += "Bico " + std::to_string(bico) + " °C - mesa " + std::to_string((int) std::lround(mesa)) + " °C\n";
        if (!obj->subtask_name.empty()) vivo += "Na impressora: " + obj->subtask_name + "\n";
        m_det_pausar->SetLabel(tx(obj->is_in_printing_pause() ? "Continuar" : "Pausar"));
        m_det_pausar->Show();
        m_det_parar->Show();
        m_det_dispositivo->Show();
    } else if (it.situacao == "imprimindo" && eh_marca(it.impressora_id)) {
        StudioMarcas::Impressora mc;
        m_det_situacao->SetForegroundColour(VERDE);
        if (marca_da_chave(it.impressora_id, mc)) {
            const int pct = std::max(0, std::min(100, int(mc.progresso)));
            sit = std::string(mc.situacao == "pausada" ? "Pausada" : "Imprimindo") + (pct > 0 ? " - " + std::to_string(pct) + "%" : "");
            m_det_barra->SetValue(pct);
            m_det_barra->Show();
            if (mc.camadas > 0) vivo += "Camada " + std::to_string(mc.camada) + " de " + std::to_string(mc.camadas) + "\n";
            if (mc.restante_min > 0)
                vivo += "Faltam " + tempo_na_tela(mc.restante_min * 60) + " - termina por volta de " + hora_daqui_a(mc.restante_min * 60) + "\n";
            vivo += "Bico " + std::to_string((int) std::lround(mc.bico)) + " °C - mesa " + std::to_string((int) std::lround(mc.mesa)) + " °C\n";
            if (!mc.arquivo.empty()) vivo += "Na impressora: " + mc.arquivo + "\n";
            vivo += mc.de_onde + "\n";
            if (!mc.horas.empty()) vivo += mc.horas + " (" + mc.fonte_horas + ")\n";
            if (mc.pausa) {
                m_det_pausar->SetLabel(tx(mc.situacao == "pausada" ? "Continuar" : "Pausar"));
                m_det_pausar->Show();
                m_det_parar->Show();
            }
        } else {
            sit = "Imprimindo";
            vivo = "Lendo a impressora...";
        }
    } else if (it.situacao == "imprimindo" || it.situacao == "mandando") {
        sit = it.situacao == "mandando" ? "Mandando..." : "Imprimindo";
        m_det_situacao->SetForegroundColour(VERDE);
        vivo = it.situacao == "mandando" ? "Mandando o arquivo para a impressora." : "A impressora não está respondendo a este computador agora.";
    } else if (it.situacao == "erro") {
        sit = "Com erro";
        m_det_situacao->SetForegroundColour(VERMELHO);
        vivo = "Por quê: " + explicar_erro(it.erro) + (it.erro.empty() ? "" : "\n\nO que a impressora disse: " + it.erro);
        if (it.erro.find("-26") != std::string::npos && it.impressora_id.rfind("PORT:", 0) != 0 && !it.impressora_id.empty())
            m_det_portal->Show();
        m_det_mandar->SetLabel(tx("Mandar de novo"));
        m_det_mandar->Show();
    } else {
        const bool pelo_portal = it.impressora_id.rfind("PORT:", 0) == 0;
        sit = it.situacao == "enviada" ? (pelo_portal ? "Na Fila da Farm" : "Mandada") : it.confirmada ? "Concluída" : "Terminou - tire a peça";
        if (it.situacao == "terminou") { m_det_barra->SetValue(100); m_det_barra->Show(); }
        if (it.situacao == "terminou" && !it.confirmada)
            vivo = "A impressão terminou. Tire a peça da mesa e toque em ✓ Está ok: a placa fica Concluída e a impressora "
                   "fica livre para a próxima sem perguntar de novo.";
        if (it.situacao == "enviada")
            vivo = pelo_portal ? "Foi para a Fila da Farm antes da versão 1.12.10, que ainda não acompanhava a mesa: veja a situação "
                                 "na Fila da Farm do portal."
                               : "Esta marca não passa a situação para programas de fora: acompanhe na tela da impressora.";
        m_det_situacao->SetForegroundColour(it.situacao == "enviada" ? AZUL : it.confirmada ? VERDE : LARANJA);
        m_det_mandar->SetLabel(tx(it.situacao == "terminou" && !it.confirmada ? "✓ Está ok" : "Mandar de novo"));
        m_det_mandar->Show();
        if (obj) m_det_dispositivo->Show();
    }
    m_det_situacao->SetLabel(tx(sit));
    m_det_vivo->SetLabel(tx(vivo));
    pronto();
}

void StudioMochilaPanel::mandar(const std::string& id_pedido, const std::string& preferida)
{
    // 1.12.10: no grupo de cópias, vai a próxima que está na fila (ou a que deu erro)
    std::string id = id_pedido;
    if (id.rfind("G:", 0) == 0) {
        const std::string g = id.substr(2);
        id.clear();
        for (const auto& x : m_itens)
            if (x.grupo == g && (x.situacao.empty() || x.situacao == "erro")) { id = x.id; break; }
        if (id.empty()) return;
    }
    const int i = posicao(id);
    if (i < 0) return;
    if (m_itens[i].situacao == "terminou" && !m_itens[i].confirmada) {
        // 1.12.27: ✓ Está ok - a peça saiu da mesa: a linha fica Concluída e a mesa limpa (não pergunta no próximo envio)
        if (MachineObject* obj = impressora(m_itens[i].impressora_id)) marcar_mesa_limpa(obj);
        auto itens = ler();
        for (auto& x : itens)
            if (x.id == id) x.confirmada = true;
        gravar(itens);
        m_itens[i].confirmada = true;
        atualizar_linhas();
        mostrar_detalhes();
        return;
    }
    const Item item = m_itens[i];
    boost::system::error_code ec;
    if (!fs::exists(item.arquivo, ec)) {
        MessageDialog dlg(this, tx("O arquivo desta placa não está mais na pasta da fila. Ela vai sair da fila."),
                          tx("Fila deste computador"), wxOK | wxICON_WARNING);
        dlg.ShowModal();
        auto itens = ler();
        itens.erase(std::remove_if(itens.begin(), itens.end(), [&](const Item& x) { return x.id == id; }), itens.end());
        gravar(itens);
        encher_fila();
        return;
    }
    std::string pref = preferida;
    if (pref.empty() && m_imp_aviso) {
        const int s = m_imp_aviso->GetSelection();
        if (s > 0 && s < (int) m_imp_ids.size()) pref = m_imp_ids[s];
    }
    StudioMandarDialog dlg(this, item, pref);
    if (dlg.ShowModal() != wxID_OK) return;
    {
        const std::string chave = dlg.escolhida();
        if (DeviceManager* dev = wxGetApp().getDeviceManager())
            if (MachineObject* obj = dev->get_my_machine(chave))
                if (!confirmar_mesa_limpa(this, obj)) return;
    }
    const std::string motivo = dlg.mandar();
    if (!motivo.empty()) {
        MessageDialog m(this, tx(motivo), tx("Mandar para a impressora"), wxOK | wxICON_WARNING);
        m.ShowModal();
        return;
    }
    m_escolhido = id;
    encher_fila(true);
    mostrar_detalhes();
}

void StudioMochilaPanel::mandar_agora(const std::string& id, const std::string& preferida)
{
    StudioMochilaPanel* p = aba_aberta().get();
    if (!p) return;
    p->encher_fila(true);
    p->mandar(id, preferida);
}

void StudioMochilaPanel::vigiar()
{
    if (!m_aviso_livre || !m_aviso_livre->GetValue() || m_perguntando) return;
    const int s = m_imp_aviso ? m_imp_aviso->GetSelection() : 0;
    if (s <= 0 || s >= (int) m_imp_ids.size()) return;
    MachineObject* obj = impressora(m_imp_ids[s]);
    StudioMarcas::Impressora mc;
    const bool marca = marca_da_chave(m_imp_ids[s], mc);
    if (!obj && !marca) return;
    const bool imprimindo = obj ? obj->is_in_printing() : (mc.situacao == "imprimindo" || mc.situacao == "pausada");
    const bool terminou = m_estava_imprimindo && !imprimindo;
    m_estava_imprimindo = imprimindo;
    if (!terminou) return;
    encher_fila();
    int prox = -1;
    for (int i = 0; i < (int) m_itens.size(); ++i)
        if (m_itens[i].situacao.empty()) { prox = i; break; }
    if (prox < 0) return;
    const std::string nome = obj ? nome_da_impressora(obj) : mc.nome;
    const Item& p = m_itens[prox];
    m_perguntando = true;
    if (wxGetApp().mainframe) wxGetApp().mainframe->RequestUserAttention();
    MessageDialog dlg(this, tx(nome + " terminou e está com a mesa com peça.\n\nTire a peça e limpe a mesa. A próxima da fila é " + p.nome +
                               " (placa " + std::to_string(p.placa) + ")."),
                      tx("Fila deste computador"), wxYES_NO | wxICON_INFORMATION);
    dlg.SetButtonLabel(wxID_YES, tx("✓ Mesa limpa, mandar a próxima"));
    dlg.SetButtonLabel(wxID_NO, tx("Agora não"));
    const int r = dlg.ShowModal();
    m_perguntando = false;
    if (r == wxID_YES) {
        if (obj) marcar_mesa_limpa(obj);
        mandar(p.id, m_imp_ids[s]);
    }
}

// 1.12.10: o arquivo é das cópias todas; só sai da pasta quando nenhuma das que ficam usa
static void apagar_arquivos_se_ninguem_usa(const StudioMochilaPanel::Item& x, const std::vector<StudioMochilaPanel::Item>& ficam)
{
    for (const auto& y : ficam)
        if (y.arquivo == x.arquivo) return;
    boost::system::error_code ec;
    fs::remove(x.arquivo, ec);
    if (!x.config.empty()) fs::remove(x.config, ec);
    if (!x.png.empty()) fs::remove(x.png, ec);
}

void StudioMochilaPanel::mover(int delta)
{
    const int de = unidade_de(m_escolhido);
    if (de < 0) return;
    const int para = de + delta;
    if (para < 0 || para >= (int) unidades().size()) return;
    mover_unidade(de, para);
}

void StudioMochilaPanel::tirar()
{
    std::vector<std::string> sair;
    std::string pergunta;
    if (m_escolhido.rfind("G:", 0) == 0) {
        const std::string g = m_escolhido.substr(2);
        int pendentes = 0;
        std::string nome;
        for (const auto& x : m_itens)
            if (x.grupo == g) {
                nome = x.nome + " (placa " + std::to_string(x.placa) + ")";
                // Do grupo saem as que não estão imprimindo nem na Farm
                if (x.situacao != "imprimindo" && x.situacao != "mandando" && x.situacao != "farm") sair.push_back(x.id);
                if (x.situacao.empty()) ++pendentes;
            }
        if (sair.empty()) return;
        if (placas_do_grupo(g) > 1) nome = nome.substr(0, nome.rfind(" (placa"));
        pergunta = "Tirar da fila as " + std::to_string(sair.size()) + (placas_do_grupo(g) > 1 ? " mesas de " : " cópias de ") + nome +
                   " que não estão imprimindo" +
                   (pendentes ? " (" + std::to_string(pendentes) + " ainda não foram)" : "") + "?";
    } else {
        const int i = posicao(m_escolhido);
        if (i < 0) return;
        sair.push_back(m_itens[i].id);
        pergunta = "Tirar " + m_itens[i].nome + " (placa " + std::to_string(m_itens[i].placa) + ") da fila?";
    }
    MessageDialog dlg(this, tx(pergunta), tx("Fila deste computador"), wxYES_NO);
    dlg.SetButtonLabel(wxID_YES, tx("Tirar da fila"));
    dlg.SetButtonLabel(wxID_NO, tx("Deixar"));
    if (dlg.ShowModal() != wxID_YES) return;
    auto itens = ler();
    std::vector<Item> ficam, saem;
    for (const auto& x : itens)
        (std::find(sair.begin(), sair.end(), x.id) == sair.end() ? ficam : saem).push_back(x);
    gravar(ficam);
    for (const auto& x : saem) apagar_arquivos_se_ninguem_usa(x, ficam);
    m_escolhido.clear();
    encher_fila();
    mostrar_detalhes();
}

void StudioMochilaPanel::limpar_mandadas()
{
    auto itens = ler();
    std::vector<Item> ficam, saem;
    for (const auto& x : itens)
        (x.situacao.empty() || x.situacao == "imprimindo" || x.situacao == "mandando" || x.situacao == "farm" ? ficam : saem).push_back(x);
    gravar(ficam);
    for (const auto& x : saem) apagar_arquivos_se_ninguem_usa(x, ficam);
    encher_fila();
    mostrar_detalhes();
}

void StudioMochilaPanel::mandar_ao_portal(const std::vector<std::string>& ids, const std::string& alvo, const std::string& serie,
                                          std::function<void(bool, std::string)> fim, const std::string& arquivo_todas,
                                          const std::string& placas_fora)
{
    if (ids.empty()) return;
    auto itens = ler();
    const Item* primeiro = nullptr;
    for (const auto& x : itens)
        if (x.id == ids.front()) primeiro = &x;
    if (!primeiro) { fim(false, "A placa não está mais na fila deste computador."); return; }
    const std::string arquivo_3mf = arquivo_todas.empty() ? primeiro->arquivo : arquivo_todas;
    // 1.12.15: no envio de várias placas, as cópias são as de cada placa (o grupo tem placas x cópias itens)
    std::map<int, int> por_placa;
    for (const auto& x : itens)
        if (std::find(ids.begin(), ids.end(), x.id) != ids.end()) ++por_placa[x.placa];
    int copias = (int) ids.size();
    if (!arquivo_todas.empty() && !por_placa.empty()) copias = std::max(1, (int) ids.size() / (int) por_placa.size());
    std::string nome = primeiro->nome.empty() ? std::string("placa") : primeiro->nome;
    if (arquivo_todas.empty()) nome = nome_do_envio(nome, primeiro->nome_placa, primeiro->placa);
    for (char& c : nome)
        if (c == '/' || c == '\\' || c == ':') c = '-';
    const int placa = std::max(1, primeiro->placa);
    std::string nome_imp = "a primeira livre da Farm";
    if (alvo == "estas") {
        nome_imp = serie;
        if (MachineObject* obj = impressora(serie)) nome_imp = nome_da_impressora(obj);
    }
    for (auto& x : itens)
        if (std::find(ids.begin(), ids.end(), x.id) != ids.end()) {
            x.situacao        = "mandando";
            x.erro.clear();
            x.terminou_em.clear();
            x.impressora_id   = alvo == "estas" ? "PORT:" + serie : "PORT:";
            x.impressora_nome = nome_imp;
            x.mandado_em      = agora_na_tela();
            x.farm_estado.clear();
            x.farm_msg.clear();
            x.farm_pct = 0;
            vistos_imprimindo().erase(x.id);
        }
    gravar(itens);
    avisar();
    std::vector<std::pair<std::string, std::string>> campos;
    if (arquivo_todas.empty())
        campos.emplace_back("placa", std::to_string(placa));
    else if (!placas_fora.empty())
        campos.emplace_back("placas_fora", placas_fora);
    campos.emplace_back("acao", "agora");
    campos.emplace_back("alvo", alvo == "estas" ? "estas" : "qualquer");
    if (alvo == "estas") campos.emplace_back("impressora", serie);
    campos.emplace_back("copias", std::to_string(copias));
    const bool varias = !arquivo_todas.empty();
    wxGetApp().studio_mandar_ordem_com_corpo(arquivo_3mf, nome + ".3mf", campos, [ids, fim, varias](bool ok, std::string msg, std::string corpo) {
        std::vector<int> tarefas;
        std::vector<std::pair<int, int>> mesas;   // 1.12.15: (mesa, placa), para casar cada placa com a sua mesa
        int lote = 0;
        if (ok) {
            json j = json::parse(corpo, nullptr, false);
            if (j.is_object()) {
                lote = j.value("lote", 0);
                if (j.contains("tarefas") && j["tarefas"].is_array())
                    for (const auto& t : j["tarefas"])
                        if (t.is_number_integer()) tarefas.push_back(t.get<int>());
                if (j.contains("mesas") && j["mesas"].is_array())
                    for (const auto& m : j["mesas"])
                        if (m.is_object()) mesas.emplace_back(m.value("id", 0), m.value("placa", 0));
            }
        }
        auto itens = ler();
        size_t k = 0;
        std::set<int> usadas;
        for (const auto& id : ids)
            for (auto& x : itens) {
                if (x.id != id) continue;
                if (!ok) {
                    x.situacao    = "erro";
                    x.erro        = msg;
                    x.terminou_em = agora_na_tela();
                } else {
                    x.situacao      = "farm";
                    x.lote_portal   = lote;
                    x.tarefa_portal = 0;
                    if (varias && !mesas.empty()) {
                        for (const auto& m : mesas)
                            if (m.second == x.placa && !usadas.count(m.first)) { x.tarefa_portal = m.first; usadas.insert(m.first); break; }
                    } else
                        x.tarefa_portal = k < tarefas.size() ? tarefas[k] : 0;
                    x.farm_estado   = "espera";
                    x.farm_msg      = msg;
                    // Portal antigo (sem as mesas na resposta): fica como mandada, sem acompanhar
                    if (x.tarefa_portal == 0) x.situacao = "enviada";
                    ++k;
                }
            }
        gravar(itens);
        avisar();
        if (StudioMochilaPanel* p = aba_aberta().get()) p->m_farm_quando = 0;
        fim(ok, msg);
    });
}

std::string StudioMochilaPanel::mandar_direto(const std::string& id, const std::string& chave)
{
    auto itens = ler();
    auto it = std::find_if(itens.begin(), itens.end(), [&](const Item& x) { return x.id == id; });
    if (it == itens.end()) return "A placa não está mais na fila deste computador.";
    StudioMandarDialog dlg(wxGetApp().mainframe, *it, chave);
    if (dlg.escolhida() != chave) return "A impressora escolhida não serve para este arquivo ou não está ligada a este computador.";
    const std::string motivo = dlg.mandar();
    avisar();
    return motivo;
}

std::string StudioMochilaPanel::mandar_varias_aqui(const std::vector<std::string>& ids, const std::string& preferida, bool dividir)
{
    if (ids.empty()) return "";
    std::vector<std::string> alvos;
    if (!preferida.empty()) alvos.push_back(preferida);
    if (dividir) {
        std::string modelo;
        for (const auto& x : ler())
            if (x.id == ids.front()) modelo = x.modelo_id;
        for (MachineObject* obj : impressoras_deste_computador()) {
            if (obj->get_dev_id() == preferida || !obj->is_online() || obj->is_in_printing()) continue;
            if (!modelo.empty() && !obj->printer_type.empty() && obj->printer_type != modelo) continue;
            alvos.push_back(obj->get_dev_id());
        }
        for (const auto& m : StudioMarcas::impressoras())
            if (m.chave != preferida && m.situacao == "livre" && !StudioHoras::oculta(m.chave)) alvos.push_back(m.chave);
    }
    int mandadas = 0;
    std::string erros;
    for (size_t k = 0; k < ids.size() && k < alvos.size(); ++k) {
        const std::string m = mandar_direto(ids[k], alvos[k]);
        if (m.empty()) ++mandadas;
        else erros += m + "\n";
    }
    const int ficam = (int) ids.size() - mandadas;
    std::string r;
    if (mandadas) r = std::to_string(mandadas) + (mandadas == 1 ? " cópia foi para a impressora" : " cópias foram para as impressoras") + ". ";
    if (ficam > 0)
        r += std::to_string(ficam) + (ficam == 1 ? " ficou" : " ficaram") + " na fila deste computador: quando uma impressora "
             "terminar, mande a próxima pela aba Mochila de Nerd 3D.";
    if (!erros.empty()) r += "\n\n" + erros;
    return r;
}

void StudioMochilaPanel::por_arquivo()
{
    wxFileDialog dlg(this, tx("Escolha o arquivo já fatiado"), wxEmptyString, wxEmptyString,
                     tx("Arquivo fatiado (*.gcode.3mf)|*.gcode.3mf|3MF (*.3mf)|*.3mf"), wxFD_OPEN | wxFD_FILE_MUST_EXIST);
    if (dlg.ShowModal() != wxID_OK) return;
    const std::string origem = into_u8(dlg.GetPath());
    const std::string id = std::to_string((long long) std::time(nullptr)) + "-a";
    std::string nome = fs::path(origem).filename().string();
    for (const char* fim : {".gcode.3mf", ".3mf"})
        if (nome.size() > std::strlen(fim) && nome.substr(nome.size() - std::strlen(fim)) == fim) { nome.resize(nome.size() - std::strlen(fim)); break; }
    std::string seguro;
    for (char c : nome) seguro += (std::isalnum((unsigned char) c) || c == '-' || c == '_') ? c : '_';
    if (seguro.size() > 60) seguro.resize(60);
    const fs::path destino = fs::path(pasta()) / (id + "-" + seguro + ".gcode.3mf");
    boost::system::error_code ec;
    fs::copy_file(fs::path(origem), destino, fs::copy_options::overwrite_existing, ec);
    if (ec) {
        MessageDialog m(this, tx("Não deu para copiar o arquivo para a fila: " + ec.message()), tx("Fila deste computador"), wxOK | wxICON_ERROR);
        m.ShowModal();
        return;
    }
    Item it;
    it.id        = id;
    it.nome      = nome;
    it.arquivo   = destino.string();
    it.criado_em = agora_na_tela();
    it.placa     = 1;
    ler_do_arquivo(it);
    if (it.tempo_s <= 0 && it.filamentos.empty()) {
        MessageDialog m(this, tx("Este arquivo não parece fatiado (não tem o G-code da placa). Fatie no Studio e use Pôr na fila."),
                        tx("Fila deste computador"), wxOK | wxICON_WARNING);
        m.ShowModal();
        fs::remove(destino, ec);
        return;
    }
    auto itens = ler();
    itens.push_back(it);
    gravar(itens);
    m_escolhido = id;
    encher_fila();
    mostrar_detalhes();
}

void StudioMochilaPanel::copiar_para_o_suporte()
{
    std::string t = "Studio dos Mochileiros " + GUI_App::studio_versao_na_tela() + "\n";
    t += "Sistema: " + into_u8(wxGetOsDescription()) + "\n";
    NetworkAgent* agente = wxGetApp().getAgent();
    if (agente && agente->is_user_login(ORCA_CLOUD_PROVIDER)) {
        std::string quem = agente->get_user_name(ORCA_CLOUD_PROVIDER);
        t += "Conta no portal: " + (quem.empty() ? std::string("entrou") : quem) + "\n";
    } else {
        t += "Conta no portal: não entrou\n";
    }
    t += std::string("Bambu Lab: ") + ((agente && agente->is_user_login(BBL_CLOUD_PROVIDER)) ? "ligada" : "não ligada") + "\n";
    t += "Impressoras deste computador: " + std::to_string(impressoras_deste_computador().size()) + "\n";
    if (!wxGetApp().studio_versao_nova.empty())
        t += "Versão nova no portal: " + wxGetApp().studio_versao_nova + "\n";
    if (wxTheClipboard->Open()) {
        wxTheClipboard->SetData(new wxTextDataObject(tx(t)));
        wxTheClipboard->Close();
        MessageDialog dlg(this, tx("Copiado. É só colar na conversa com a equipe.\n\n" + t), tx("Dados para o suporte"),
                          wxOK | wxICON_INFORMATION);
        dlg.ShowModal();
    }
}

// ---- Ajustes do Nerd novos (1.12.08) ----
// Hugo, 18/12/2026: "deixe uma mensagem caso tenha novos ajustes do nerd, para que possa fazer o download". O Studio
// guarda a versão de cada ajuste que já viu (studio_ajustes_vistos) e, quando a lista do portal chega com um novo ou com
// versão maior, avisa. Os ligados que mudaram são buscados de novo ao tocar em Atualizar (os valores seguem escondidos).

void GUI_App::studio_conferir_ajustes_novos(bool pela_pessoa)
{
    if (pela_pessoa) m_studio_ajustes_pela_pessoa = true;
    studio_ajustes_listar();
}

std::string GUI_App::studio_resumo_dos_ajustes() const
{
    bool chegou = false;
    std::string erro;
    const auto lista = studio_lista_de_ajustes(&chegou, &erro);
    if (!chegou) return "Ainda não buscou os Ajustes do Nerd. Toque em Procurar ajustes novos.";
    if (!erro.empty()) return erro;
    int liberados = 0;
    for (const auto& a : lista)
        if (!a.rascunho) ++liberados;
    std::string t = std::to_string(liberados) + (liberados == 1 ? " Ajuste do Nerd disponível." : " Ajustes do Nerd disponíveis.");
    const auto ligados = studio_ajustes_ligados();
    if (!ligados.empty()) {
        t += "\nLigados agora: ";
        for (size_t i = 0; i < ligados.size(); ++i)
            t += (i ? ", " : "") + ligados[i].nome + " (versão " + std::to_string(ligados[i].versao) + ")";
    }
    return t;
}

void GUI_App::studio_avisar_ajustes_novos()
{
    const bool pela_pessoa = m_studio_ajustes_pela_pessoa;
    m_studio_ajustes_pela_pessoa = false;
    bool chegou = false;
    std::string erro;
    const auto lista = studio_lista_de_ajustes(&chegou, &erro);
    StudioMochilaPanel::avisar();
    if (!chegou || !erro.empty() || lista.empty() || !app_config) {
        if (pela_pessoa && !erro.empty()) {
            MessageDialog dlg(mainframe, wxString::FromUTF8(erro.c_str()), wxString::FromUTF8("Ajustes do Nerd"), wxOK | wxICON_INFORMATION);
            dlg.ShowModal();
        }
        return;
    }
    json vistos = json::object();
    bool primeira = true;
    const std::string guardado = app_config->get("studio_ajustes_vistos");
    if (!guardado.empty()) {
        json j = json::parse(guardado, nullptr, false);
        if (j.is_object()) { vistos = j; primeira = false; }
    }
    const auto ligados = studio_ajustes_ligados();
    std::vector<std::string> novos;
    std::vector<int> atualizar;
    json agora = vistos;
    for (const auto& a : lista) {
        if (a.rascunho) continue;
        const std::string k = std::to_string(a.id);
        agora[k] = a.versao;
        if (!vistos.contains(k)) {
            novos.push_back(a.nome + " - novo");
        } else if (vistos[k].is_number() && vistos[k].get<int>() < a.versao) {
            novos.push_back(a.nome + " - versão " + std::to_string(a.versao));
            for (const auto& l : ligados)
                if (l.id == a.id) atualizar.push_back(a.id);
        }
    }
    app_config->set("studio_ajustes_vistos", agora.dump());
    app_config->save();
    // Na primeira vez só guarda o que já existe (não é "novo" para quem acabou de instalar)
    if (primeira && !pela_pessoa) return;
    if (novos.empty()) {
        if (pela_pessoa) {
            MessageDialog dlg(mainframe, wxString::FromUTF8("Nenhum Ajuste do Nerd novo. Você já tem a lista mais nova."),
                              wxString::FromUTF8("Ajustes do Nerd"), wxOK | wxICON_INFORMATION);
            dlg.ShowModal();
        }
        return;
    }
    std::string t = "Chegaram Ajustes do Nerd novos:\n\n";
    for (const auto& n : novos) t += "- " + n + "\n";
    t += atualizar.empty() ? "\nPara usar, abra as configurações do processo, na aba Mochila de Nerd 3D."
                           : "\nAlguns que você está usando mudaram. Atualizar busca a versão nova agora.";
    if (mainframe) mainframe->RequestUserAttention();
    if (atualizar.empty()) {
        MessageDialog dlg(mainframe, wxString::FromUTF8(t.c_str()), wxString::FromUTF8("Ajustes do Nerd novos"), wxOK | wxICON_INFORMATION);
        dlg.ShowModal();
        return;
    }
    MessageDialog dlg(mainframe, wxString::FromUTF8(t.c_str()), wxString::FromUTF8("Ajustes do Nerd novos"), wxYES_NO | wxICON_INFORMATION);
    dlg.SetButtonLabel(wxID_YES, wxString::FromUTF8("Atualizar os que uso"));
    dlg.SetButtonLabel(wxID_NO, wxString::FromUTF8("Depois"));
    if (dlg.ShowModal() == wxID_YES)
        for (int id : atualizar) studio_ajuste_ativar(id);
}

}} // namespace Slic3r::GUI
