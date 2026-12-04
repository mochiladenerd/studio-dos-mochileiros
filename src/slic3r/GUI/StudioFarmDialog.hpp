#ifndef slic3r_GUI_StudioFarmDialog_hpp_
#define slic3r_GUI_StudioFarmDialog_hpp_

// Studio dos Mochileiros (1.11.13): "Enviar para a Farm" dos perfis que não são Bambu.
//
// Por que uma janela própria e não a "Imprimir placa" da Bambu: aquela só abre com perfil Bambu e depende da lista
// de dispositivos do Orca, que nos perfis de outras marcas é conduzida pelo agente da própria impressora (Moonraker,
// Snapmaker...) e tentaria falar direto com ela. Aqui a lista vem do portal (/api/v1/printers) e o envio vai pelo
// mesmo POST /api/v1/printers/<chave>/imprimir da janela da Bambu, sem tocar no caminho de quem usa o próprio
// servidor de impressão (o "Imprimir" de sempre continua no menu do botão).

#include <string>
#include <vector>
#include <utility>

#include <wx/treectrl.h>

#include "GUI_App.hpp"
#include "GUI_Utils.hpp"

class wxStaticText;
class Button;
class ComboBox;

namespace Slic3r { namespace GUI {

class Plater;

class StudioFarmDialog : public DPIDialog
{
public:
    // Abre a janela para a placa atual (já fatiada: o botão só fica ativo assim).
    static void abrir(Plater* plater);

    explicit StudioFarmDialog(Plater* plater);

protected:
    void on_dpi_changed(const wxRect& suggested_rect) override;

private:
    using Impressora = GUI_App::StudioImpressoraDaFarm;

    Plater*                  m_plater{nullptr};
    wxStaticText*            m_resumo{nullptr};
    wxTreeCtrl*              m_arvore{nullptr};
    ComboBox*                m_destino{nullptr};
    wxStaticText*            m_aviso{nullptr};
    Button*                  m_enviar{nullptr};
    Button*                  m_cancelar{nullptr};
    std::vector<Impressora>  m_impressoras;
    std::vector<std::string> m_destinos;   // "agora", "separacao", "fila", o id do lote ou "exportar", na ordem do combo
    std::vector<wxString>    m_rotulos;
    std::string              m_modelo_fatiado;  // printer_model do perfil (o modelo para o qual a placa foi fatiada)
    bool                     m_enviando{false};
    bool                     m_lista_chegou{false};

    const Impressora* escolhida() const;
    std::string       destino() const;
    // A chave que vai no endereço do POST: a escolhida ou, para separação e lote (a Fila escolhe a impressora),
    // a primeira do mesmo modelo, senão a primeira da lista.
    std::string       chave_para(const std::string& destino) const;
    // 1 = mesmo modelo, 0 = não dá para saber (perfil sem printer_model), -1 = outro modelo.
    int               mesmo_modelo(const Impressora& i) const;

    void montar_arvore();
    void montar_destinos();
    std::pair<std::string, std::string> m_lote;   // o lote do "Enviar para um lote..." (id, nome)
    int  m_destino_anterior{0};
    void atualizar();
    void enviar();
};

}} // namespace Slic3r::GUI

#endif
