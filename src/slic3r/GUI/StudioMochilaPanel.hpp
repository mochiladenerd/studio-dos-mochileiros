#pragma once

// Studio dos Mochileiros 1.12.06 - a aba "Mochila de Nerd 3D" no alto, junto de Preparação, Pré-visualizar, Dispositivo,
// Projeto e Calibração (Hugo, 16/12/2026). Junta o que é da marca: a versão (para o cliente dizer qual usa), a fila deste
// computador, as contas ligadas e a ajuda.
//
// A fila deste computador é para quem só tem o fatiador, sem o portal: vai pondo placas fatiadas na fila e manda depois,
// uma de cada vez. Cada item é o .gcode.3mf da placa, guardado na pasta de dados do Studio, e a fila sobrevive a fechar o
// programa (fila.json na mesma pasta). Mandar = abrir o arquivo no Studio e usar o Imprimir placa de sempre.

#include <string>
#include <vector>

#include <wx/scrolwin.h>

class wxStaticText;
class wxListCtrl;
class wxSizer;

namespace Slic3r { namespace GUI {

class Plater;

class StudioMochilaPanel : public wxScrolledWindow
{
public:
    explicit StudioMochilaPanel(wxWindow* parent);

    // Põe a placa atual (já fatiada) na fila deste computador. Devolve false e avisa quando não deu.
    static bool por_na_fila(Plater* plater);
    // Avisa a aba aberta (se houver) que a fila ou a versão mudaram.
    static void avisar();

    void atualizar();

private:
    struct Item {
        std::string id, nome, arquivo, criado_em, mandado_em;
        int placa = 1;
    };
    static std::string pasta();
    static std::vector<Item> ler();
    static void gravar(const std::vector<Item>& itens);

    void encher_fila();
    int  escolhido() const;          // índice na lista (só as que esperam) ou -1
    void mover(int de, int para);
    void abrir_e_imprimir();
    void tirar();
    void limpar_mandadas();
    void copiar_para_o_suporte();
    wxSizer* quadro(const wxString& titulo, wxSizer*& dentro);

    wxStaticText* m_versao{nullptr};
    wxStaticText* m_versao_situacao{nullptr};
    wxStaticText* m_contas{nullptr};
    wxStaticText* m_fila_vazia{nullptr};
    wxListCtrl*   m_lista{nullptr};
    std::vector<Item> m_esperando;
    int           m_mandadas{0};
};

}} // namespace Slic3r::GUI
