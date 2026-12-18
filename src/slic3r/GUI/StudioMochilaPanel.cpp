#include "StudioMochilaPanel.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <functional>
#include <regex>
#include <set>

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
#include <wx/notebook.h>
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
#include "GUI_App.hpp"
#include "MainFrame.hpp"
#include "MsgDialog.hpp"
#include "Plater.hpp"
#include "PartPlate.hpp"
#include "SelectMachine.hpp"
#include "StudioHoras.hpp"
#include "Jobs/PrintJob.hpp"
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
    void show_error_info(wxString msg, int, wxString, wxString) override
    {
        const std::string id = m_id, erro = into_u8(msg);
        wxGetApp().CallAfter([id, erro]() { StudioMochilaPanel::marcar(id, "erro", erro.empty() ? "Não deu para mandar." : erro); });
    }
    void set_range(int r) override { m_range = r; }
    void set_cancel_callback(CancelFn) override {}
    void set_progress(int) override {}
    void set_status_text(const char*) override {}
    int  get_range() const override { return m_range; }

private:
    std::string m_id;
    int m_range{100};
};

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
                     {"terminou_em", it.terminou_em}});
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

bool StudioMochilaPanel::por_na_fila(Plater* plater)
{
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
    itens.push_back(it);
    gravar(itens);
    avisar();

    int esperando = 0;
    for (const auto& x : itens)
        if (x.situacao.empty()) ++esperando;
    MessageDialog dlg(wxGetApp().mainframe,
                      tx("A placa " + std::to_string(indice + 1) + " de " + projeto + " entrou na fila deste computador. " +
                         "Agora são " + std::to_string(esperando) + " na fila.\n\nPara mandar, abra a aba Mochila de Nerd 3D."),
                      tx("Fila deste computador"), wxOK | wxICON_INFORMATION);
    dlg.ShowModal();
    return true;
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
    for (auto& x : itens)
        if (x.id == id) {
            achou      = true;
            x.situacao = situacao;
            x.erro     = erro;
            if (situacao == "terminou" || situacao == "erro") x.terminou_em = agora_na_tela();
        }
    if (!achou) return;
    gravar(itens);
    avisar();
    if (situacao == "erro") {
        MessageDialog dlg(wxGetApp().mainframe, tx("Não deu para mandar para a impressora.\n\n" + erro), tx("Fila deste computador"),
                          wxOK | wxICON_ERROR);
        dlg.ShowModal();
    }
}

// ---- A janela "Mandar para a impressora" ----

namespace {

struct Bandeja {
    int ams = -1, slot = -1;   // ams 255 = carretel externo
    std::string tipo, cor, nome;
};

std::vector<Bandeja> bandejas(MachineObject* obj)
{
    std::vector<Bandeja> v;
    Bandeja externo;
    externo.ams  = VIRTUAL_TRAY_MAIN_ID;
    externo.slot = 0;
    externo.nome = "Carretel externo";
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
        auto* nome = new wxStaticText(this, wxID_ANY, tx(item.nome + " - Placa " + std::to_string(item.placa)));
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

        auto* meio = new wxBoxSizer(wxHORIZONTAL);
        // Impressoras
        auto* esq = new wxBoxSizer(wxVERTICAL);
        auto* ti = new wxStaticText(this, wxID_ANY, tx("Impressora - só as do mesmo modelo do arquivo"));
        ti->SetFont(ti->GetFont().Bold());
        esq->Add(ti, 0, wxBOTTOM, FromDIP(6));
        m_lista = new wxListBox(this, wxID_ANY, wxDefaultPosition, wxSize(FromDIP(330), FromDIP(170)));
        esq->Add(m_lista, 1, wxEXPAND);
        m_fora = new wxStaticText(this, wxID_ANY, wxEmptyString);
        m_fora->SetForegroundColour(CINZA);
        esq->Add(m_fora, 0, wxTOP, FromDIP(6));
        meio->Add(esq, 1, wxEXPAND | wxRIGHT, b);

        // Cores e opções
        auto* dir = new wxBoxSizer(wxVERTICAL);
        m_titulo_cores = new wxStaticText(this, wxID_ANY, tx("Cores do arquivo -> AMS"));
        m_titulo_cores->SetFont(m_titulo_cores->GetFont().Bold());
        dir->Add(m_titulo_cores, 0, wxBOTTOM, FromDIP(6));
        m_cores = new wxFlexGridSizer(3, FromDIP(6), FromDIP(8));
        m_cores->AddGrowableCol(2, 1);
        dir->Add(m_cores, 0, wxEXPAND);
        auto* to = new wxStaticText(this, wxID_ANY, tx("Opções da impressora"));
        to->SetFont(to->GetFont().Bold());
        dir->Add(to, 0, wxTOP | wxBOTTOM, FromDIP(10));
        m_nivelar   = new wxCheckBox(this, wxID_ANY, tx("Nivelar a mesa"));
        m_timelapse = new wxCheckBox(this, wxID_ANY, tx("Timelapse"));
        m_fluxo     = new wxCheckBox(this, wxID_ANY, tx("Calibrar o fluxo"));
        m_nivelar->SetValue(true);
        dir->Add(m_nivelar, 0, wxBOTTOM, FromDIP(4));
        dir->Add(m_timelapse, 0, wxBOTTOM, FromDIP(4));
        dir->Add(m_fluxo, 0, wxBOTTOM, FromDIP(4));
        meio->Add(dir, 1, wxEXPAND);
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
        int sel = 0;
        for (MachineObject* obj : impressoras_deste_computador()) {
            const bool serve = m_item.modelo_id.empty() || obj->printer_type == m_item.modelo_id;
            if (!serve) {
                fora += (fora.empty() ? "" : ", ") + nome_da_impressora(obj) + " (" + StudioMochilaPanel::nome_do_modelo(obj->printer_type) + ")";
                continue;
            }
            if (obj->get_dev_id() == preferida) sel = (int) m_ids.size();
            m_ids.push_back(obj->get_dev_id());
            m_lista->Append(tx(nome_da_impressora(obj) + " - " + situacao_da_impressora(obj)));
        }
        if (!fora.empty())
            m_fora->SetLabel(tx("Não servem para este arquivo: " + fora + "."));
        if (m_ids.empty()) {
            m_lista->Append(tx(m_item.modelo_id.empty() ? "Nenhuma impressora deste computador ligada."
                                                        : "Nenhuma " + StudioMochilaPanel::nome_do_modelo(m_item.modelo_id) +
                                                              " deste computador ligada."));
            m_lista->Disable();
            m_ok->Disable();
        } else {
            m_lista->SetSelection(sel);
        }
        m_lista->Bind(wxEVT_LISTBOX, [this](wxCommandEvent&) { montar_cores(); });
        montar_cores();
        CentreOnParent();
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
        MachineObject* obj = impressora(dev_id);
        if (!obj) return "A impressora não está mais ligada a este computador.";
        if (!obj->is_online()) return nome_da_impressora(obj) + " está desligada ou sem sinal.";
        if (obj->is_in_printing()) return nome_da_impressora(obj) + " está imprimindo agora.";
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
        job->set_project_name(m_item.nome);

        // Mapa da AMS: uma posição por filamento do projeto (os que a placa não usa ficam -1 / 255)
        int maior = 0;
        for (const auto& f : m_item.filamentos) maior = std::max(maior, f.id);
        json v0 = json::array(), v1 = json::array();
        bool usa_ams = false;
        for (int i = 1; i <= maior; ++i) {
            int tray = -1;
            json item_v1 = {{"ams_id", 255}, {"slot_id", 255}};
            for (size_t k = 0; k < m_item.filamentos.size() && k < m_escolhas.size(); ++k) {
                if (m_item.filamentos[k].id != i) continue;
                const int s = m_escolhas[k] ? m_escolhas[k]->GetSelection() : -1;
                if (s < 0 || s >= (int) m_bandejas.size()) continue;
                const Bandeja& bj = m_bandejas[s];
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
    void montar_cores()
    {
        m_cores->Clear(true);
        m_escolhas.clear();
        MachineObject* obj = impressora(escolhida());
        m_bandejas = bandejas(obj);
        if (m_item.filamentos.empty()) {
            m_cores->Add(new wxStaticText(this, wxID_ANY, tx("Este arquivo não diz as cores: vai o que está na impressora.")));
            m_cores->AddSpacer(1);
            m_cores->AddSpacer(1);
        }
        std::set<int> usadas;
        for (const auto& f : m_item.filamentos) {
            auto* amostra = new wxPanel(this, wxID_ANY, wxDefaultPosition, wxSize(FromDIP(16), FromDIP(16)));
            amostra->SetBackgroundColour(cor_wx(f.cor));
            m_cores->Add(amostra, 0, wxALIGN_CENTER_VERTICAL);
            std::string rot = f.tipo;
            if (f.gramas > 0) rot += " (" + gramas_na_tela(f.gramas) + ")";
            m_cores->Add(new wxStaticText(this, wxID_ANY, tx(rot)), 0, wxALIGN_CENTER_VERTICAL);
            auto* esc = new wxChoice(this, wxID_ANY);
            int melhor = (int) m_bandejas.size() - 1, nota = 1 << 30;
            for (int i = 0; i < (int) m_bandejas.size(); ++i) {
                const Bandeja& bj = m_bandejas[i];
                esc->Append(tx(bj.nome));
                if (bj.ams == VIRTUAL_TRAY_MAIN_ID) continue;
                int n = (maiusculas(bj.tipo) == maiusculas(f.tipo) ? 0 : 1000) + distancia(bj.cor, f.cor) + (usadas.count(i) ? 400 : 0);
                if (n < nota) { nota = n; melhor = i; }
            }
            usadas.insert(melhor);
            esc->SetSelection(melhor);
            m_cores->Add(esc, 1, wxEXPAND);
            m_escolhas.push_back(esc);
        }
        m_titulo_cores->SetLabel(tx(obj && obj->HasAms() ? "Cores do arquivo -> AMS de " + nome_da_impressora(obj)
                                                         : "Cores do arquivo -> carretel"));
        Layout();
        Fit();
    }

    StudioMochilaPanel::Item  m_item;
    std::vector<std::string>  m_ids;
    std::vector<Bandeja>      m_bandejas;
    std::vector<wxChoice*>    m_escolhas;
    wxListBox*                m_lista{nullptr};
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

    m_abas = new wxNotebook(this, wxID_ANY);
    m_abas->AddPage(montar_fila(m_abas), tx("Fila deste computador"), true);
    m_abas->AddPage(montar_contas(m_abas), tx("Contas e impressoras"));
    m_abas->AddPage(montar_versao(m_abas), tx("Versão e ajuda"));
    principal->Add(m_abas, 1, wxEXPAND | wxALL, borda);
    SetSizer(principal);

    m_vigia = new wxTimer(this);
    Bind(wxEVT_TIMER, [this](wxTimerEvent&) { vigiar(); }, m_vigia->GetId());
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
    ligar_o_aviso_do_envio();
    atualizar();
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
    m_imp_aviso = new wxChoice(p, wxID_ANY);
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
        MachineObject* obj = impressora(m_itens[i].impressora_id);
        if (!obj) return;
        if (obj->is_in_printing_pause()) obj->command_task_resume();
        else obj->command_task_pause();
    });
    m_det_parar = new wxButton(m_det, wxID_ANY, tx("Parar"));
    m_det_parar->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        const int i = posicao(m_escolhido);
        if (i < 0) return;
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

wxWindow* StudioMochilaPanel::montar_contas(wxWindow* pai)
{
    auto* p = new wxPanel(pai);
    const int b = FromDIP(12);
    auto* raiz = new wxBoxSizer(wxVERTICAL);
    auto* aviso = new wxStaticText(p, wxID_ANY, tx("As contas ficam só neste computador: não vão para o portal e não abrem em outro computador."));
    aviso->SetForegroundColour(CINZA);
    raiz->Add(aviso, 0, wxALL, b);

    auto quadro = [p](const char* t) {
        auto* c = new wxStaticBoxSizer(wxVERTICAL, p, tx(t));
        c->GetStaticBox()->SetFont(c->GetStaticBox()->GetFont().Bold());
        return c;
    };
    // Portal
    auto* q_portal = quadro("Portal Mochila de Nerd");
    m_contas_portal = new wxStaticText(p, wxID_ANY, wxEmptyString);
    q_portal->Add(m_contas_portal, 0, wxALL, FromDIP(8));
    raiz->Add(q_portal, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, b);

    // Bambu
    auto* q_bambu = quadro("Bambu Lab");
    m_contas_bambu = new wxStaticText(p, wxID_ANY, wxEmptyString);
    q_bambu->Add(m_contas_bambu, 0, wxALL, FromDIP(8));
    m_contas_impressoras = new wxStaticText(p, wxID_ANY, wxEmptyString);
    q_bambu->Add(m_contas_impressoras, 0, wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(8));
    auto* bb = new wxBoxSizer(wxHORIZONTAL);
    m_bambu_ligar = new wxButton(p, wxID_ANY, tx("+ Ligar conta Bambu Lab"));
    m_bambu_ligar->SetBackgroundColour(LARANJA);
    m_bambu_ligar->SetForegroundColour(*wxWHITE);
    m_bambu_ligar->Bind(wxEVT_BUTTON, [](wxCommandEvent&) { wxGetApp().studio_ligar_conta_bambu(); });
    m_bambu_desligar = new wxButton(p, wxID_ANY, tx("Desligar conta Bambu Lab"));
    m_bambu_desligar->Bind(wxEVT_BUTTON, [](wxCommandEvent&) { wxGetApp().studio_desligar_conta_bambu(); });
    auto* levar = new wxButton(p, wxID_ANY, tx("Levar para o portal (Fábrica)"));
    levar->SetToolTip(tx("Para quem tem a Fábrica: a conta passa a funcionar pelo portal, com Fila da Farm e ordens."));
    levar->Bind(wxEVT_BUTTON, [](wxCommandEvent&) { wxGetApp().studio_levar_bambu_ao_portal(); });
    bb->Add(m_bambu_ligar, 0, wxRIGHT, FromDIP(6));
    bb->Add(m_bambu_desligar, 0, wxRIGHT, FromDIP(6));
    bb->Add(levar, 0);
    q_bambu->Add(bb, 0, wxALL, FromDIP(8));
    raiz->Add(q_bambu, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, b);

    // Outras
    auto* q_outras = quadro("Anycubic e impressoras na rede");
    q_outras->Add(new wxStaticText(p, wxID_ANY, tx("Anycubic com a conta neste computador e as outras marcas (Snapmaker, Creality, "
                                                    "Flashforge, Wondermaker, Elegoo, Prusa e Klipper) chegam na próxima versão.")),
                  0, wxALL, FromDIP(8));
    auto* bo = new wxBoxSizer(wxHORIZONTAL);
    auto* any = new wxButton(p, wxID_ANY, tx("+ Ligar conta Anycubic no portal"));
    any->Bind(wxEVT_BUTTON, [](wxCommandEvent&) { wxGetApp().studio_ligar_anycubic_no_portal(); });
    auto* rede = new wxButton(p, wxID_ANY, tx("+ Impressora na rede (IP)"));
    rede->Bind(wxEVT_BUTTON, [](wxCommandEvent&) { wxGetApp().studio_impressora_na_rede(); });
    bo->Add(any, 0, wxRIGHT, FromDIP(6));
    bo->Add(rede, 0);
    q_outras->Add(bo, 0, wxALL, FromDIP(8));
    raiz->Add(q_outras, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, b);

    p->SetSizer(raiz);
    return p;
}

wxWindow* StudioMochilaPanel::montar_versao(wxWindow* pai)
{
    auto* p = new wxPanel(pai);
    const int b = FromDIP(12);
    auto* raiz = new wxBoxSizer(wxVERTICAL);

    auto* q_v = new wxStaticBoxSizer(wxVERTICAL, p, tx("Versão do Studio"));
    q_v->GetStaticBox()->SetFont(q_v->GetStaticBox()->GetFont().Bold());
    m_versao = new wxStaticText(p, wxID_ANY, tx("v" + GUI_App::studio_versao_na_tela()));
    m_versao->SetFont(m_versao->GetFont().Bold().Scaled(1.6f));
    q_v->Add(m_versao, 0, wxALL, FromDIP(8));
    m_versao_situacao = new wxStaticText(p, wxID_ANY, wxEmptyString);
    q_v->Add(m_versao_situacao, 0, wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(8));
    auto* bv = new wxBoxSizer(wxHORIZONTAL);
    auto* procurar = new wxButton(p, wxID_ANY, tx("Procurar versão nova"));
    procurar->Bind(wxEVT_BUTTON, [](wxCommandEvent&) { wxGetApp().studio_procurar_versao_nova(true); });
    auto* copiar = new wxButton(p, wxID_ANY, tx("Copiar dados para o suporte"));
    copiar->SetToolTip(tx("Copia a versão, o sistema e a conta para colar na conversa com a equipe."));
    copiar->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { copiar_para_o_suporte(); });
    bv->Add(procurar, 0, wxRIGHT, FromDIP(6));
    bv->Add(copiar, 0);
    q_v->Add(bv, 0, wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(8));
    raiz->Add(q_v, 0, wxEXPAND | wxALL, b);

    auto* q_a = new wxStaticBoxSizer(wxVERTICAL, p, tx("Ajustes do Nerd"));
    q_a->GetStaticBox()->SetFont(q_a->GetStaticBox()->GetFont().Bold());
    m_ajustes = new wxStaticText(p, wxID_ANY, wxEmptyString);
    q_a->Add(m_ajustes, 0, wxALL, FromDIP(8));
    auto* ba = new wxBoxSizer(wxHORIZONTAL);
    auto* conferir = new wxButton(p, wxID_ANY, tx("Procurar ajustes novos"));
    conferir->Bind(wxEVT_BUTTON, [](wxCommandEvent&) { wxGetApp().studio_conferir_ajustes_novos(true); });
    ba->Add(conferir, 0);
    q_a->Add(ba, 0, wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(8));
    raiz->Add(q_a, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, b);

    auto* q_h = new wxStaticBoxSizer(wxVERTICAL, p, tx("Ajuda"));
    q_h->GetStaticBox()->SetFont(q_h->GetStaticBox()->GetFont().Bold());
    q_h->Add(new wxStaticText(p, wxID_ANY, tx("Os Ajustes do Nerd ficam nas configurações do processo, na aba Mochila de Nerd 3D.\n"
                                               "O botão laranja Mochila de Nerd, ao lado do Imprimir placa, põe na fila deste computador "
                                               "e, com a Fábrica, manda para a Fila da Farm do portal.")),
             0, wxALL, FromDIP(8));
    auto* portal = new wxButton(p, wxID_ANY, tx("Abrir o portal Mochila de Nerd"));
    portal->Bind(wxEVT_BUTTON, [](wxCommandEvent&) {
        std::string url = wxGetApp().studio_endereco_do_portal();
        if (url.empty()) url = "https://mochiladenerd.com.br";
        wxLaunchDefaultBrowser(tx(url));
    });
    q_h->Add(portal, 0, wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(8));
    raiz->Add(q_h, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, b);

    p->SetSizer(raiz);
    return p;
}

void StudioMochilaPanel::atualizar()
{
    // Versão
    const std::string nova = wxGetApp().studio_versao_nova;
    m_versao_situacao->SetLabel(nova.empty() ? tx("Para conferir se há uma mais nova, toque em Procurar versão nova.")
                                             : tx("Versão nova no portal: " + nova + ". Toque em Procurar versão nova para baixar."));
    m_versao_situacao->SetForegroundColour(nova.empty() ? CINZA : LARANJA);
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
    if (agente && agente->is_user_login(ORCA_CLOUD_PROVIDER)) {
        std::string quem = agente->get_user_nickname(ORCA_CLOUD_PROVIDER);
        if (quem.empty()) quem = agente->get_user_name(ORCA_CLOUD_PROVIDER);
        m_contas_portal->SetLabel(tx("Entrou" + (quem.empty() ? std::string() : " como " + quem) + "."));
    } else {
        m_contas_portal->SetLabel(tx("Não entrou. A fila e as impressoras deste computador funcionam sem o portal."));
    }
    const bool bambu = agente && agente->is_user_login(BBL_CLOUD_PROVIDER);
    std::string b;
    if (bambu) {
        std::string quem = agente->get_user_name(BBL_CLOUD_PROVIDER);
        b = "Ligada neste computador" + (quem.empty() ? std::string() : " (" + quem + ")") + ".";
    } else {
        b = "Não ligada. Ligue para ver e mandar para as suas impressoras Bambu daqui.";
    }
    m_contas_bambu->SetLabel(tx(b));
    m_bambu_ligar->Show(!bambu);
    m_bambu_desligar->Show(bambu);
    std::string imps;
    for (MachineObject* obj : impressoras_deste_computador()) {
        StudioHoras::pedir(obj->get_dev_id());
        std::string l = "- " + nome_da_impressora(obj);
        if (!obj->printer_type.empty()) l += " (" + nome_do_modelo(obj->printer_type) + ")";
        l += ": " + situacao_da_impressora(obj);
        l += obj->is_lan_mode_printer() ? " - rede local" : " - nuvem";
        const std::string h = StudioHoras::texto(obj->get_dev_id());
        if (!h.empty()) l += " - " + h;
        imps += l + "\n";
    }
    m_contas_impressoras->SetLabel(tx(imps.empty() ? "Nenhuma impressora deste computador ainda." : imps));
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
    if (m_imp_ids.size() == 1) m_imp_aviso->SetString(0, tx("Nenhuma impressora deste computador"));
    m_imp_aviso->SetSelection(sel);
}

int StudioMochilaPanel::posicao(const std::string& id) const
{
    for (int i = 0; i < (int) m_itens.size(); ++i)
        if (m_itens[i].id == id) return i;
    return -1;
}

void StudioMochilaPanel::encher_fila(bool forcar)
{
    m_itens = ler();
    std::string assinatura;
    for (const auto& it : m_itens) assinatura += it.id + "|";
    if (posicao(m_escolhido) < 0) m_escolhido = m_itens.empty() ? "" : m_itens.front().id;

    if (forcar || assinatura != m_assinatura) {
        m_assinatura = assinatura;
        m_lista->Freeze();
        m_lista_sizer->Clear(true);
        m_linhas.clear();
        for (const auto& it : m_itens) {
            Linha ln;
            ln.id = it.id;
            ln.painel = new wxPanel(m_lista, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_SIMPLE);
            auto* s = new wxBoxSizer(wxHORIZONTAL);
            s->Add(new wxStaticBitmap(ln.painel, wxID_ANY, miniatura(it.png, FromDIP(52))), 0, wxALL, FromDIP(6));
            auto* txt = new wxBoxSizer(wxVERTICAL);
            auto* nome = new wxStaticText(ln.painel, wxID_ANY, tx(it.nome + " - Placa " + std::to_string(it.placa)));
            nome->SetFont(nome->GetFont().Bold());
            txt->Add(nome);
            std::string l2;
            if (!it.modelo_id.empty()) l2 += nome_do_modelo(it.modelo_id);
            if (it.tempo_s > 0) l2 += (l2.empty() ? "" : " - ") + tempo_na_tela(it.tempo_s);
            if (it.gramas > 0) l2 += (l2.empty() ? "" : " - ") + gramas_na_tela(it.gramas);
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
            const std::string id = it.id;
            ln.mandar->Bind(wxEVT_BUTTON, [this, id](wxCommandEvent&) { mandar(id); });
            dir->Add(ln.mandar, 0, wxALIGN_RIGHT | wxTOP, FromDIP(4));
            s->Add(dir, 0, wxALIGN_CENTER_VERTICAL | wxALL, FromDIP(8));
            ln.painel->SetSizer(s);
            clique_no_cartao(ln.painel, [this, id]() { escolher(id); });
            m_lista_sizer->Add(ln.painel, 0, wxEXPAND | wxALL, FromDIP(4));
            m_linhas.push_back(ln);
        }
        if (m_itens.empty()) {
            auto* vazia = new wxStaticText(m_lista, wxID_ANY, tx("A fila está vazia. Fatie uma placa e use o botão Mochila de Nerd > "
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

// Situação de cada cartão (sem remontar), a cada 3 s. Também percebe quando a impressão terminou.
void StudioMochilaPanel::atualizar_linhas()
{
    bool mudou = false;
    int na_fila = 0, imprimindo = 0, mandadas = 0;
    for (auto& it : m_itens) {
        MachineObject* obj = impressora(it.impressora_id);
        if (it.situacao == "imprimindo" || it.situacao == "mandando") {
            if (obj && obj->is_in_printing()) {
                vistos_imprimindo().insert(it.id);
                if (it.situacao == "mandando") { it.situacao = "imprimindo"; mudou = true; }
            } else if (obj && obj->is_online() && vistos_imprimindo().count(it.id)) {
                it.situacao    = obj->print_status == "FAILED" ? "erro" : "terminou";
                it.erro        = obj->print_status == "FAILED" ? "A impressora parou com erro ou foi parada." : "";
                it.terminou_em = agora_na_tela();
                vistos_imprimindo().erase(it.id);
                mudou = true;
            }
        }
        if (it.situacao.empty()) ++na_fila;
        else if (it.situacao == "imprimindo" || it.situacao == "mandando") ++imprimindo;
        else ++mandadas;
    }
    if (mudou) {
        // Grava só a situação nova por cima do arquivo (outra parte pode ter mudado a fila)
        auto itens = ler();
        for (auto& x : itens)
            for (const auto& it : m_itens)
                if (x.id == it.id) { x.situacao = it.situacao; x.erro = it.erro; x.terminou_em = it.terminou_em; }
        gravar(itens);
    }
    std::string r = std::to_string(na_fila) + " na fila";
    if (imprimindo) r += " - " + std::to_string(imprimindo) + " imprimindo";
    if (mandadas) r += " - " + std::to_string(mandadas) + " já mandadas";
    m_resumo->SetLabel(tx(r));

    for (auto& ln : m_linhas) {
        const int i = posicao(ln.id);
        if (i < 0) continue;
        const Item& it = m_itens[i];
        MachineObject* obj = impressora(it.impressora_id);
        std::string sit;
        wxColour cor = CINZA;
        int pct = -1;
        if (it.situacao.empty()) { sit = (i == 0 || (i > 0 && !m_itens[i - 1].situacao.empty())) ? "Próxima" : "Na fila"; cor = LARANJA; }
        else if (it.situacao == "mandando") { sit = "Mandando..."; cor = AZUL; }
        else if (it.situacao == "imprimindo") {
            pct = obj ? obj->mc_print_percent : 0;
            sit = (obj && obj->is_in_printing_pause()) ? "Pausada - " + std::to_string(pct) + "%" : "Imprimindo - " + std::to_string(pct) + "%";
            cor = VERDE;
        } else if (it.situacao == "erro") { sit = "Com erro"; cor = VERMELHO; }
        else { sit = it.terminou_em.empty() ? "Mandada" : "Terminou " + it.terminou_em.substr(it.terminou_em.size() > 5 ? it.terminou_em.size() - 5 : 0); cor = AZUL; }
        ln.situacao->SetLabel(tx(sit));
        ln.situacao->SetForegroundColour(cor);
        ln.impressora->SetLabel(tx(it.impressora_nome.empty() ? "" : "em " + it.impressora_nome));
        ln.barra->Show(pct >= 0);
        if (pct >= 0) ln.barra->SetValue(std::max(0, std::min(100, pct)));
        ln.mandar->Show(it.situacao.empty() || it.situacao == "erro" || it.situacao == "terminou");
        ln.mandar->SetLabel(tx(it.situacao.empty() ? "Mandar" : "Mandar de novo"));
        ln.painel->SetBackgroundColour(ln.id == m_escolhido ? wxColour(255, 240, 225) : wxNullColour);
        ln.painel->Layout();
        ln.painel->Refresh();
    }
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
    const int i = posicao(m_escolhido);
    const bool tem = i >= 0;
    m_det_mandar->Show(false);
    m_det_pausar->Show(false);
    m_det_parar->Show(false);
    m_det_dispositivo->Show(false);
    m_det_barra->Show(false);
    if (!tem) {
        m_det_titulo->SetLabel(tx("Detalhes"));
        m_det_situacao->SetLabel(wxEmptyString);
        m_det_vivo->SetLabel(wxEmptyString);
        m_det_info->SetLabel(tx("Toque numa linha da fila."));
        if (!m_det_foto_de.empty()) { m_det_foto->SetBitmap(miniatura("", FromDIP(150))); m_det_foto_de.clear(); }
        m_det->Layout();
        return;
    }
    const Item& it = m_itens[i];
    m_det_titulo->SetLabel(tx(it.nome + " - Placa " + std::to_string(it.placa)));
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
    if (!it.mandado_em.empty()) info += "Mandada em " + it.mandado_em + "\n";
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
    } else if ((it.situacao == "imprimindo" || it.situacao == "mandando") && obj) {
        const int pct = std::max(0, std::min(100, obj->mc_print_percent));
        sit = it.situacao == "mandando" ? "Mandando..." : (obj->is_in_printing_pause() ? "Pausada - " : "Imprimindo - ") + std::to_string(pct) + "%";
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
    } else if (it.situacao == "imprimindo" || it.situacao == "mandando") {
        sit = "Imprimindo";
        m_det_situacao->SetForegroundColour(VERDE);
        vivo = "A impressora não está respondendo a este computador agora.";
    } else if (it.situacao == "erro") {
        sit = "Com erro";
        m_det_situacao->SetForegroundColour(VERMELHO);
        m_det_mandar->SetLabel(tx("Mandar de novo"));
        m_det_mandar->Show();
    } else {
        sit = "Terminou";
        m_det_situacao->SetForegroundColour(AZUL);
        m_det_mandar->SetLabel(tx("Mandar de novo"));
        m_det_mandar->Show();
        if (obj) m_det_dispositivo->Show();
    }
    m_det_situacao->SetLabel(tx(sit));
    m_det_vivo->SetLabel(tx(vivo));
    m_det->Layout();
}

void StudioMochilaPanel::mandar(const std::string& id, const std::string& preferida)
{
    const int i = posicao(id);
    if (i < 0) return;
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

void StudioMochilaPanel::vigiar()
{
    if (!m_aviso_livre || !m_aviso_livre->GetValue() || m_perguntando) return;
    const int s = m_imp_aviso ? m_imp_aviso->GetSelection() : 0;
    if (s <= 0 || s >= (int) m_imp_ids.size()) return;
    MachineObject* obj = impressora(m_imp_ids[s]);
    if (!obj) return;
    const bool imprimindo = obj->is_in_printing();
    const bool terminou = m_estava_imprimindo && !imprimindo;
    m_estava_imprimindo = imprimindo;
    if (!terminou) return;
    encher_fila();
    int prox = -1;
    for (int i = 0; i < (int) m_itens.size(); ++i)
        if (m_itens[i].situacao.empty()) { prox = i; break; }
    if (prox < 0) return;
    const std::string nome = nome_da_impressora(obj);
    const Item& p = m_itens[prox];
    m_perguntando = true;
    if (wxGetApp().mainframe) wxGetApp().mainframe->RequestUserAttention();
    MessageDialog dlg(this, tx(nome + " terminou.\n\nTire a peça da mesa antes. A próxima da fila é " + p.nome + " (placa " +
                               std::to_string(p.placa) + ")."),
                      tx("Fila deste computador"), wxYES_NO | wxICON_INFORMATION);
    dlg.SetButtonLabel(wxID_YES, tx("Mandar a próxima"));
    dlg.SetButtonLabel(wxID_NO, tx("Agora não"));
    const int r = dlg.ShowModal();
    m_perguntando = false;
    if (r == wxID_YES) mandar(p.id, m_imp_ids[s]);
}

void StudioMochilaPanel::mover(int delta)
{
    const int de = posicao(m_escolhido);
    const int para = de + delta;
    if (de < 0 || para < 0 || para >= (int) m_itens.size()) return;
    auto itens = ler();
    int ia = -1, ib = -1;
    for (int i = 0; i < (int) itens.size(); ++i) {
        if (itens[i].id == m_itens[de].id) ia = i;
        if (itens[i].id == m_itens[para].id) ib = i;
    }
    if (ia < 0 || ib < 0) return;
    std::swap(itens[ia], itens[ib]);
    gravar(itens);
    encher_fila(true);
}

void StudioMochilaPanel::tirar()
{
    const int i = posicao(m_escolhido);
    if (i < 0) return;
    const Item escolhida = m_itens[i];
    MessageDialog dlg(this, tx("Tirar " + escolhida.nome + " (placa " + std::to_string(escolhida.placa) + ") da fila?"),
                      tx("Fila deste computador"), wxYES_NO);
    dlg.SetButtonLabel(wxID_YES, tx("Tirar da fila"));
    dlg.SetButtonLabel(wxID_NO, tx("Deixar"));
    if (dlg.ShowModal() != wxID_YES) return;
    auto itens = ler();
    itens.erase(std::remove_if(itens.begin(), itens.end(), [&](const Item& x) { return x.id == escolhida.id; }), itens.end());
    gravar(itens);
    boost::system::error_code ec;
    fs::remove(escolhida.arquivo, ec);
    if (!escolhida.config.empty()) fs::remove(escolhida.config, ec);
    if (!escolhida.png.empty()) fs::remove(escolhida.png, ec);
    m_escolhido.clear();
    encher_fila();
    mostrar_detalhes();
}

void StudioMochilaPanel::limpar_mandadas()
{
    auto itens = ler();
    std::vector<Item> ficam;
    for (const auto& x : itens) {
        if (x.situacao.empty() || x.situacao == "imprimindo" || x.situacao == "mandando") {
            ficam.push_back(x);
        } else {
            boost::system::error_code ec;
            fs::remove(x.arquivo, ec);
            if (!x.config.empty()) fs::remove(x.config, ec);
            if (!x.png.empty()) fs::remove(x.png, ec);
        }
    }
    gravar(ficam);
    encher_fila();
    mostrar_detalhes();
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
