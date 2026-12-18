#ifndef slic3r_StudioMarcas_hpp_
#define slic3r_StudioMarcas_hpp_

// Studio 1.12.09 (Hugo, 18/12/2026): "faça a conexão com todas elas... para quem for usar ficar bem mais simples" e
// "se der para usar a nuvem use, senão faça do modo que der". Tudo aqui fica só neste computador (data_dir), sem a
// Fábrica: as contas Anycubic (várias, pela nuvem da Anycubic, o mesmo caminho do portal), as impressoras das outras
// marcas (pela nuvem quando a marca tem uma aberta - Prusa Connect, Obico -, senão pela rede local) e as várias contas
// Bambu (o plug-in da Bambu só fica numa conta por vez: guardamos o login de cada uma e trocamos com um toque).

#include <functional>
#include <string>
#include <vector>

namespace Slic3r { namespace GUI { namespace StudioMarcas {

// Uma impressora que não é da Bambu nem do portal, no mesmo jeito para a lista, a fila e os detalhes.
struct Impressora
{
    std::string chave;        // "ANYC<id>" (nuvem Anycubic) ou "REDE<id>" (cadastrada à mão)
    std::string marca;        // Anycubic, Snapmaker, Creality, Flashforge, Wondermaker, Elegoo, Prusa, Klipper
    std::string nome;
    std::string modelo;
    std::string de_onde;      // "Nuvem Anycubic - conta X", "Rede local - 192.168.0.10", "Nuvem Prusa Connect"...
    std::string situacao;     // livre, imprimindo, pausada, desligada, terminou, erro, sem_leitura
    std::string arquivo;
    double      progresso{0}; // 0 a 100
    int         restante_min{0};
    int         camada{0}, camadas{0};
    double      bico{0}, mesa{0};
    bool        ao_vivo{false};   // a marca passa a situação para programas de fora
    bool        pausa{false};     // aceita pausar, continuar e parar daqui
    std::string horas;            // "1.284 h impressas - 912 impressões" (Klipper) ou contadas pelo Studio
    std::string fonte_horas;
    std::vector<std::string> slots; // "PLA #FF0000" da caixa de cores (ACE), quando houver
};

// ---- Anycubic (várias contas)
struct ContaAnycubic
{
    int         id{0};
    std::string apelido, email, token, acesso, erro, ligada_em;
};
std::vector<ContaAnycubic> contas_anycubic();
// Entra com e-mail e senha (a senha não é guardada: só o acesso que a Anycubic devolve). Roda a rede: chamar fora da tela.
bool anycubic_entrar(const std::string& email, const std::string& senha, const std::string& apelido, std::string& texto);
void anycubic_sair(int id);

// ---- Impressoras das outras marcas
struct NaRede
{
    int         id{0};
    std::string marca;      // como a pessoa escolheu
    std::string nome, modelo;
    std::string jeito;      // moonraker, crealityprint, flashforge, elegoolink, prusalink, prusaconnect, obico, octoprint
    std::string endereco;   // IP[:porta] ou o endereço da nuvem
    std::string chave_api, usuario, senha;
};
struct Marca
{
    std::string nome;
    std::string modelos;                       // exemplo, para a tela
    std::vector<std::pair<std::string, std::string>> jeitos; // (jeito, texto); o primeiro é o recomendado
};
const std::vector<Marca>& marcas();
std::string texto_do_jeito(const std::string& jeito);
bool jeito_pela_nuvem(const std::string& jeito);
std::vector<NaRede> na_rede();
void guardar_na_rede(NaRede impressora); // id 0 = nova
void tirar_na_rede(int id);
// Procura impressoras Klipper/Moonraker na rede (portas 80 e 7125) a partir do IP deste computador. Demora alguns segundos.
std::vector<std::string> procurar_na_rede(const std::function<void(int feito, int total)>& andamento);
bool testar(NaRede& impressora, std::string& texto); // completa a porta quando acha

// ---- Situação de todas (lida em segundo plano a cada 10 s; a tela só pega a cópia)
std::vector<Impressora> impressoras();
void atualizar_em_segundo_plano();
void quando_mudar(std::function<void()> fn); // chamado na linha da tela

// ---- Ações (rodam a rede: chamar fora da tela)
// `arquivo` é o .gcode.3mf da fila; o G-code da `placa` sai de dentro dele.
bool mandar(const std::string& chave, const std::string& arquivo, int placa, const std::string& nome, std::string& texto);
bool comando(const std::string& chave, const std::string& acao, std::string& texto); // pausar, continuar, parar
std::string extrair_gcode(const std::string& arquivo_3mf, int placa);              // caminho do .gcode ou ""

// ---- Várias contas Bambu
struct ContaBambu
{
    std::string uid, nome, apelido, login; // login = o que o plug-in devolve, para trocar de volta
    bool        ativa{false};
};
std::vector<ContaBambu> contas_bambu();
void bambu_guardar_a_ativa();                       // depois de cada login
bool bambu_usar(const std::string& uid, std::string& texto);
void bambu_esquecer(const std::string& uid);

}}} // namespace Slic3r::GUI::StudioMarcas

#endif
