#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <string.h>
#include <ctype.h>
#include <limits.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <netdb.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <pthread.h>
#include <signal.h>
#include <csse2310a4.h>
#include <semaphore.h>
#include "ratsgame.h"

#define MIN_CMD_LINE_ARGS 3
#define MAX_CMD_LINE_ARGS 4
#define EXIT_STATUS_INVALID_ARGS 9
#define EXIT_STATUS_ADDR_FAILURE 3
#define LISTEN_BACKLOG 10
#define MAX_PLAYERS 4
#define MAX_DECK_LENGTH 104
#define MAX_NAME_LENGTH 32
#define INITIAL_PENDING_GAMES_CAPACITY 100
#define CARDS_PER_PLAYER 13
#define CARDS_STRING_LENGTH 2
#define HAND_STRING_LENGTH                                                     \
    ((CARDS_PER_PLAYER * CARDS_STRING_LENGTH) + 1) // +1 for null terminator
#define P1_INDEX 0
#define P2_INDEX 1
#define P3_INDEX 2
#define P4_INDEX 3
#define NUM_TRICKS CARDS_PER_PLAYER // 13
#define MAX_CONNECTION_LIMIT 10000
#define CONNECTION_LIMIT_ARG 1
#define GREETING_ARG 2
#define PORTNUMBER_ARG 3

struct Game; // forward declaration

// stores information about single player
typedef struct {
    int fd; // socket fd for player
    char name[MAX_NAME_LENGTH]; // player's name
    struct Game* game; // pointer to game player is part of
    PlayerHand hand; // player's current hand of cards
} PlayerInfo;

// stores information about single game in server
typedef struct Game {
    char gameName[MAX_NAME_LENGTH]; // name of game
    char* greeting; // greeting message for players
    PlayerInfo* players[MAX_PLAYERS]; // array of pointers to players in game
    int numPlayers; // number of players currently in game
    pthread_mutex_t lock; // mutex to protect access to players array
} Game;

typedef struct {
    Game** pendingGames; // array of pointers to games waiting to start
    int numPendingGames; // number of games currently pending
    int capacityPendingGames; // capacity of pending games array
    pthread_mutex_t lock; // mutex to protect pending games array
} Server;

// stores server statistics and connection control data
typedef struct {
    unsigned int playersConnected; // current number of connected players
    unsigned int totalPlayers; // total number of players ever connected
    unsigned int gamesRunning; // number of games currently running
    unsigned int gamesCompleted; // number of completed games
    unsigned int gamesTerminated; // number of terminated / aborted games
    unsigned int
            totalTricksPlayed; // total number of tricks played across all games
    pthread_mutex_t lock; // mutex to protect access to server stats
    sem_t connectionSlots; // semaphore controlling concurrent player
                           // connections
    unsigned int connectionLimit; // maximum allowed concurrent connections
} ServerStats;

// stores arguments for player handling thread
typedef struct {
    PlayerInfo* player; // pointer to player info
    Server* server; // pointer to server
    const char* greeting; // greeting message for player
    ServerStats* stats; // pointer to server statistics
} PlayerThread;

/* block_sigpipe_sighup()
 * ----------------------
 * Blocks SIGPIPE and SIGHUP signals for calling thread to prevent
 * server crash when writing to closed sockets or handling SIGHUP
 * asynchronously
 */
void block_sigpipe_sighup(void)
{
    sigset_t set;
    sigemptyset(&set);
    sigaddset(&set, SIGHUP);
    sigaddset(&set, SIGPIPE);
    pthread_sigmask(SIG_BLOCK, &set,
            NULL); // block so writes to closed sockets don't crash server
}

/* sighup_thread()
 * ---------------
 * Thread function that waits for SIGHUP signals and prints current server
 * statistics to stderr
 *
 * arg: pointer to ServerStats struct
 */
void* sighup_thread(void* arg)
{
    ServerStats* stats = (ServerStats*)arg;
    sigset_t set;
    int sig;

    sigemptyset(&set);
    sigaddset(&set, SIGHUP);

    while (true) {
        sigwait(&set, &sig);

        pthread_mutex_lock(&stats->lock);
        fprintf(stderr, "Players connected: %u\n", stats->playersConnected);
        fprintf(stderr, "Total players connected: %u\n", stats->totalPlayers);
        fprintf(stderr, "Num games running: %u\n", stats->gamesRunning);
        fprintf(stderr, "Num games completed: %u\n", stats->gamesCompleted);
        fprintf(stderr, "Terminated games: %u\n", stats->gamesTerminated);
        fprintf(stderr, "Total tricks played: %u\n", stats->totalTricksPlayed);
        fflush(stderr);
        pthread_mutex_unlock(&stats->lock);
    }

    return NULL;
}

/* init_server()
 * -------------
 * Initialises server struct, allocates memory for pending games array,
 * and initialises its mutex
 *
 * server: pointer to Server struct to initialize
 */
void init_server(Server* server)
{
    server->capacityPendingGames
            = INITIAL_PENDING_GAMES_CAPACITY; // initial array size
    server->numPendingGames = 0;
    server->pendingGames
            = (Game**)malloc(sizeof(Game*) * server->capacityPendingGames);
    pthread_mutex_init(&server->lock, NULL);
}

/* find_pending_game()
 * -------------------
 * Searches for pending game with given name
 *
 * server: pointer to Server struct
 * name: name of game to search
 *
 * Returns: pointer to Game if found, otherwise NULL
 */
Game* find_pending_game(Server* server, const char* name)
{
    pthread_mutex_lock(&server->lock);
    for (int i = 0; i < server->numPendingGames; i++) {
        if (strcmp(server->pendingGames[i]->gameName, name) == 0) {
            pthread_mutex_unlock(&server->lock);
            return server->pendingGames[i];
        }
    }
    pthread_mutex_unlock(&server->lock);
    return NULL;
}

/* add_pending_game()
 * ------------------
 * Adds new game to server's pending games list. Expands array if capacity
 * reached
 *
 * server: pointer to Server struct
 * name: name of new game
 * greeting: greeting message for game
 *
 * Returns: pointer to newly created Game
 */
Game* add_pending_game(Server* server, const char* name, const char* greeting)
{
    Game* game = malloc(sizeof(Game));
    strncpy(game->gameName, name, sizeof(game->gameName) - 1);
    game->gameName[sizeof(game->gameName) - 1] = '\0';
    game->greeting = strdup(greeting);
    game->numPlayers = 0;
    pthread_mutex_init(&game->lock, NULL);

    for (int i = 0; i < MAX_PLAYERS; i++) {
        game->players[i] = NULL;
    }

    pthread_mutex_lock(&server->lock);

    // expand array if needed
    if (server->numPendingGames == server->capacityPendingGames) {
        server->capacityPendingGames *= 2;
        server->pendingGames = (Game**)realloc((void*)server->pendingGames,
                sizeof(Game*) * server->capacityPendingGames);
    }

    server->pendingGames[server->numPendingGames++] = game;
    pthread_mutex_unlock(&server->lock);

    return game;
}

/* remove_pending_game()
 * ---------------------
 * Removes game from server's pending games list
 *
 * server: pointer to Server struct
 * game: pointer to Game to remove
 */
void remove_pending_game(Server* server, Game* game)
{
    pthread_mutex_lock(&server->lock);
    bool gameExists = false;
    int gameIndex = 0;

    for (int i = 0; i < server->numPendingGames; i++) {
        if (server->pendingGames[i] == game) {
            gameExists = true;
            gameIndex = i;
            break;
        }
    }

    if (gameExists) {
        for (int j = gameIndex; j < server->numPendingGames - 1; j++) {
            server->pendingGames[j] = server->pendingGames[j + 1];
        }
        server->numPendingGames--;
    }

    pthread_mutex_unlock(&server->lock);
}

/* get_trick_winner()
 * ------------------
 * Determines which player won trick based on leading suit and card ranks
 *
 * ranks: array of ranks played in trick
 * suits: array of suits played in trick
 * leadingSuit: suit led in trick
 *
 * Returns: index of winning player
 */
int get_trick_winner(char ranks[MAX_PLAYERS], const char suits[MAX_PLAYERS],
        char leadingSuit)
{
    int trickWinner = -1;
    int highestRank = -1;

    // find winner in leading suit
    for (int i = 0; i < MAX_PLAYERS; i++) {
        if (suits[i] == leadingSuit) {
            int value = get_rank_value(ranks[i]);
            if (value > highestRank) {
                highestRank = value;
                trickWinner = i;
            }
        }
    }

    return trickWinner;
}

/* sort_players_alphabetical()
 * ---------------------------
 * Sorts array of PlayerInfo pointers alphabetically by player name
 *
 * players: array of PlayerInfo pointers
 * numPlayers: number of players in array
 */
void sort_players_alphabetical(PlayerInfo* players[], int numPlayers)
{
    for (int i = 0; i < numPlayers - 1; i++) {
        for (int j = i + 1; j < numPlayers; j++) {
            if (strcmp(players[i]->name, players[j]->name) > 0) {
                PlayerInfo* temp = players[i];
                players[i] = players[j];
                players[j] = temp;
            }
        }
    }
}

/* distribute_cards()
 * ------------------
 * Distributes deck of cards to player hand strings
 *
 * deck: pointer to deck of cards
 * handStrings: array of strings representing player hands
 * handIndexes: current indexes in each hand string
 * numPlayers: number of players
 * cardsPerPlayer: number of cards per player
 */
void distribute_cards(const char* deck, char* handStrings[], int handIndexes[],
        int numPlayers, int cardsPerPlayer)
{
    for (int card = 0; card < cardsPerPlayer; card++) {
        for (int player = 0; player < numPlayers; player++) {
            int deckIndex = (card * numPlayers + player) * 2;
            handStrings[player][handIndexes[player]++] = deck[deckIndex];
            handStrings[player][handIndexes[player]++] = deck[deckIndex + 1];
        }
    }
}

/* announce_game_start()
 * ---------------------
 * Sends initial team information to each player
 *
 * fdPlayers: array of player socket file descriptors
 * numPlayers: number of players
 * nameP1: name of player 1
 * nameP2: name of player 2
 * nameP3: name of player 3
 * nameP4: name of player 4
 */
void announce_game_start(int fdPlayers[], int numPlayers, const char* nameP1,
        const char* nameP2, const char* nameP3, const char* nameP4)
{
    for (int i = 0; i < numPlayers; i++) {
        dprintf(fdPlayers[i], "MTeam 1: %s, %s\n", nameP1, nameP3);
        dprintf(fdPlayers[i], "MTeam 2: %s, %s\n", nameP2, nameP4);
    }
}

/* parse_all_hands()
 * -----------------
 * Parses all player hand strings into PlayerHand structs
 *
 * players: array of PlayerInfo pointers
 * handStrings: array of hand strings
 * numPlayers: number of players
 */
void parse_all_hands(PlayerInfo* players[], char* handStrings[], int numPlayers)
{
    for (int i = 0; i < numPlayers; i++) {
        parse_hand(&players[i]->hand, handStrings[i]);
    }
}

/* send_hands_players()
 * --------------------
 * Sends H-prefixed hand strings to each player
 *
 * fdPlayers: array of player socket file descriptors
 * handStrings: array of hand strings
 * numPlayers: number of players
 */
void send_hands_players(int fdPlayers[], char* handStrings[], int numPlayers)
{
    for (int i = 0; i < numPlayers; i++) {
        dprintf(fdPlayers[i], "H%s\n", handStrings[i]);
    }
}

/* init_game_players()
 * -------------------
 * Initialises players array and file descriptors, sorting players
 * alphabetically
 *
 * game: pointer to Game struct
 * players: array of PlayerInfo pointers to fill
 * fdPlayers: array of file descriptors to fill
 */
void init_game_players(Game* game, PlayerInfo* players[], int fdPlayers[])
{
    // initalise player arrays and fds
    for (int i = 0; i < MAX_PLAYERS; i++) {
        players[i] = game->players[i];
    }

    sort_players_alphabetical(players, MAX_PLAYERS);

    // update game struct with sorted players
    for (int i = 0; i < MAX_PLAYERS; i++) {
        game->players[i] = players[i];
        fdPlayers[i] = players[i]->fd;
    }
}

/* early_game_termination()
 * ------------------------
 * Handles case when player disconnects during a game. Notifies other players,
 * frees resources, and updates server statistics
 *
 * game: pointer to Game struct
 * stats: pointer to ServerStats struct
 * players: array of PlayerInfo pointers
 * fdPlayers: array of player socket fds
 * disconnectedPlayerIndex: index of disconnected player
 */
void early_game_termination(Game* game, ServerStats* stats,
        PlayerInfo* players[], int fdPlayers[], int disconnectedPlayerIndex)
{
    // notify all players about disconnected player
    for (int j = 0; j < MAX_PLAYERS; j++) {
        dprintf(fdPlayers[j], "M%s disconnected early\n",
                players[disconnectedPlayerIndex]->name);
        dprintf(fdPlayers[j], "O\n");
    }

    // release connection slots & free hands for all players
    for (int j = 0; j < MAX_PLAYERS; j++) {
        sem_post(&stats->connectionSlots);
        free_hand(&game->players[j]->hand);
    }

    // update server statistics
    pthread_mutex_lock(&stats->lock);
    stats->playersConnected -= MAX_PLAYERS; // all players disconnected
    stats->gamesRunning--;
    stats->gamesTerminated++;
    pthread_mutex_unlock(&stats->lock);

    free(game);
    pthread_exit(NULL);
}

/* get_card_or_disconnect()
 * ------------------------
 * Prompts player for a card or detects disconnection
 *
 * fd: player's socket fd
 * currentPlayer: pointer to PlayerInfo
 * isLeader: true if player leading trick
 * leadingSuit: suit led in trick
 * rank: pointer to store rank received
 * suit: pointer to store suit received
 * disconnected: pointer to bool to indicate disconnection
 * validCard: pointer to bool to indicate if card valid
 */
void get_card_or_disconnect(int fd, PlayerInfo* currentPlayer, bool isLeader,
        char leadingSuit, char* rank, char* suit, bool* disconnected,
        bool* validCard)
{
    if (isLeader) {
        dprintf(fd, "L\n"); // leader prompt
    } else {
        dprintf(fd, "P%c\n", leadingSuit); // follow suit
    }

    char* line = read_line_fd(fd);
    if (line == NULL) {
        *disconnected = true;
        *validCard = false;
        return;
    }

    *rank = line[0];
    *suit = line[1];
    free(line);
    *disconnected = false;
    *validCard = is_valid_card(*rank, *suit, &currentPlayer->hand, leadingSuit);
}

/* process_played_card()
 * ---------------------
 * Removes card from player hand, notifies other players, and sets leading suit
 *
 * currentPlayer: pointer to PlayerInfo
 * playerIndex: index of player in turn order
 * fdPlayers: array of player fds
 * rank: pointer to rank of card played
 * suit: pointer to suit of card played
 * leadingSuit: pointer to current leading suit
 */
void process_played_card(PlayerInfo* currentPlayer, int playerIndex,
        int fdPlayers[], const char* rank, const char* suit, char* leadingSuit)
{
    // remove card from player's hand
    remove_card(&currentPlayer->hand, *suit, *rank);

    dprintf(currentPlayer->fd, "A\n"); // signal player's card was accepted

    // display played card to other players
    for (int j = 0; j < MAX_PLAYERS; j++) {
        if (j != playerIndex) {
            dprintf(fdPlayers[j], "M%s plays %c%c\n", currentPlayer->name,
                    *rank, *suit);
        }
    }

    if (*leadingSuit == '\0') {
        *leadingSuit = *suit;
    }
}

/* update_trick_results()
 * ----------------------
 * Updates trick counters and prints trick results to players
 *
 * leaderIndex: index of player who won trick
 * fdPlayers: array of player fds
 * players: array of PlayerInfo pointers
 * stats: pointer to ServerStats
 * tricksTeam1: pointer to team 1 trick counter
 * tricksTeam2: pointer to team 2 trick counter
 */
void update_trick_results(int leaderIndex, int fdPlayers[],
        PlayerInfo* players[], ServerStats* stats, int* tricksTeam1,
        int* tricksTeam2)
{
    if (leaderIndex == 0 || leaderIndex == 2) { // P1 or P3
        (*tricksTeam1)++;
    } else { // P2 or P4
        (*tricksTeam2)++;
    }

    for (int j = 0; j < MAX_PLAYERS; j++) {
        dprintf(fdPlayers[j], "M%s won\n", players[leaderIndex]->name);
    }

    // update server stats
    pthread_mutex_lock(&stats->lock);
    stats->totalTricksPlayed++;
    pthread_mutex_unlock(&stats->lock);
}

/* conclude_game()
 * ---------------
 * Determines game winner, sends results to players, frees hands, and updates
 * server stats
 *
 * fdPlayers: array of player fds
 * stats: pointer to ServerStats
 * game: pointer to Game struct
 * tricksTeam1: total tricks won by team 1
 * tricksTeam2: total tricks won by team 2
 */
void conclude_game(int fdPlayers[], ServerStats* stats, Game* game,
        int tricksTeam1, int tricksTeam2)
{
    int teamWon;
    int tricksWon;

    if (tricksTeam1 >= tricksTeam2) {
        teamWon = 1;
        tricksWon = tricksTeam1;
    } else {
        teamWon = 2;
        tricksWon = tricksTeam2;
    }

    for (int i = 0; i < MAX_PLAYERS; i++) {
        dprintf(fdPlayers[i], "MWinner is Team %d (%d tricks won)\n", teamWon,
                tricksWon);
        dprintf(fdPlayers[i], "O\n"); // signal player game is over
    }

    // release connection slots and free hands
    for (int i = 0; i < MAX_PLAYERS; i++) {
        sem_post(&stats->connectionSlots);
        free_hand(&game->players[i]->hand);
    }

    // update server statistics
    pthread_mutex_lock(&stats->lock);
    stats->gamesRunning--;
    stats->gamesCompleted++;
    pthread_mutex_unlock(&stats->lock);

    free(game);
}

/* setup_game()
 * ------------
 * Prepares game by initialising players, shuffle deck, deal cards,
 * parse hands, announce game start, and send hands to players
 *
 * game: pointer to Game struct
 * players: array of PlayerInfo pointers
 * fdPlayers: array of player socket fds
 * handStrings: array to store hand strings
 * stats: pointer to ServerStats
 */
void setup_game(Game* game, PlayerInfo* players[MAX_PLAYERS],
        int fdPlayers[MAX_PLAYERS], char** handStrings, ServerStats* stats)
{
    pthread_mutex_lock(&stats->lock);
    stats->gamesRunning++;
    pthread_mutex_unlock(&stats->lock);

    init_game_players(game, players, fdPlayers);
    pthread_mutex_unlock(&game->lock);

    char* deck = get_random_deck();

    // allocate hand strings
    for (int i = 0; i < MAX_PLAYERS; i++) {
        // each hand string has 13 cards * 2 chars + null terminator
        handStrings[i] = malloc(HAND_STRING_LENGTH);
    }
    int handIndexes[MAX_PLAYERS] = {0, 0, 0, 0};

    distribute_cards(
            deck, handStrings, handIndexes, MAX_PLAYERS, CARDS_PER_PLAYER);

    // null-terminate hand strings
    for (int i = 0; i < MAX_PLAYERS; i++) {
        handStrings[i][HAND_STRING_LENGTH - 1] = '\0';
    }

    parse_all_hands(players, handStrings, MAX_PLAYERS);

    announce_game_start(fdPlayers, MAX_PLAYERS, players[P1_INDEX]->name,
            players[P2_INDEX]->name, players[P3_INDEX]->name,
            players[P4_INDEX]->name);

    send_hands_players(fdPlayers, handStrings, MAX_PLAYERS);

    for (int i = 0; i < MAX_PLAYERS; i++) {
        dprintf(fdPlayers[i], "MStarting the game\n");
    }

    free(deck);
}

/* play_game_loop()
 * ----------------
 * Main loop of game, executing each trick, handling card plays,
 * and concluding game
 *
 * players: array of PlayerInfo pointers
 * fdPlayers: array of player socket fds
 * stats: pointer to ServerStats
 * game: pointer to Game struct
 */
void play_game_loop(PlayerInfo* players[MAX_PLAYERS],
        int fdPlayers[MAX_PLAYERS], ServerStats* stats, Game* game)
{
    int leaderIndex = 0; // P1 leads
    int tricksTeam1 = 0;
    int tricksTeam2 = 0;

    for (int trick = 0; trick < NUM_TRICKS; trick++) {
        char leadingSuit = '\0';
        char playedRanks[MAX_PLAYERS];
        char playedSuits[MAX_PLAYERS];

        // each player plays card in turn
        for (int i = 0; i < MAX_PLAYERS; i++) {
            int playerIndex = (leaderIndex + i) % MAX_PLAYERS;
            int fd = fdPlayers[playerIndex];
            PlayerInfo* currentPlayer = players[playerIndex];
            bool isLeader = (i == 0);
            char rank;
            char suit;

            while (true) {
                bool disconnected;
                bool validCard;

                get_card_or_disconnect(fd, currentPlayer, isLeader, leadingSuit,
                        &rank, &suit, &disconnected, &validCard);

                if (disconnected) {
                    // handle early disconnect
                    early_game_termination(
                            game, stats, players, fdPlayers, playerIndex);
                    return;
                }
                if (validCard) {
                    break;
                }
            }
            process_played_card(currentPlayer, playerIndex, fdPlayers, &rank,
                    &suit, &leadingSuit);
            playedRanks[playerIndex] = rank;
            playedSuits[playerIndex] = suit;
        }
        leaderIndex = get_trick_winner(playedRanks, playedSuits, leadingSuit);
        update_trick_results(leaderIndex, fdPlayers, players, stats,
                &tricksTeam1, &tricksTeam2);
    }
    conclude_game(fdPlayers, stats, game, tricksTeam1, tricksTeam2);
}

/* game_thread()
 * -------------
 * Thread function for executing game from setup to conclusion.
 *
 * arg: pointer to Game struct
 * stats: pointer to ServerStats
 *
 * Returns: NULL
 */
void* game_thread(void* arg, ServerStats* stats)
{
    Game* game = (Game*)arg;

    PlayerInfo* players[MAX_PLAYERS];
    int fdPlayers[MAX_PLAYERS];
    char* handStrings[MAX_PLAYERS];

    setup_game(game, players, fdPlayers, handStrings, stats);

    // cleanup hand strings
    for (int i = 0; i < MAX_PLAYERS; i++) {
        free(handStrings[i]);
    }

    play_game_loop(players, fdPlayers, stats, game);

    pthread_exit(NULL);
}

/* is_valid_connection_limit()
 * ---------------------------
 * Checks if given string represents valid connection limit (numeric and within
 * allowed range)
 *
 * connectionLimitStr: string to validate
 *
 * Returns: true if valid, otherwise false
 */
bool is_valid_connection_limit(const char* connectionLimitStr)
{
    if (connectionLimitStr == NULL || *connectionLimitStr == '\0') {
        return false;
    }

    const char* ptr = connectionLimitStr;
    if (*ptr == '+') {
        ptr++; // skip '+'
    }

    if (*ptr == '\0') {
        return false; // string is just '' or '+'
    }

    while (*ptr) {
        if (!isdigit(*ptr)) {
            return false;
        }
        ptr++;
    }

    int value = atoi(connectionLimitStr);
    if (value < 0 || value > MAX_CONNECTION_LIMIT) {
        return false;
    }

    return true;
}

/* handle_listen_error()
 * ---------------------
 * Prints error and exits when server cannot bind or listen on port
 *
 * ai: pointer to addrinfo struct
 * sockfd: socket file descriptor
 * port: port number string
 */
void handle_listen_error(struct addrinfo* ai, int sockfd, const char* port)
{
    if (ai) {
        freeaddrinfo(ai);
    }
    if (sockfd >= 0) {
        close(sockfd);
    }
    fprintf(stderr, "ratsserver: unable to listen on given port \"%s\"\n",
            port);
    exit(EXIT_STATUS_ADDR_FAILURE);
}

/* open_listen()
 * -------------
 * Opens a listening TCP socket on given port.
 *
 * port: port number string (0 for any available port)
 *
 * Returns: listening socket file descriptor
 */
int open_listen(const char* port)
{
    // obtained from server-multithreaded.c (week10)
    struct addrinfo* ai = 0;
    struct addrinfo hints;
    memset(&hints, 0, sizeof(struct addrinfo));
    hints.ai_family = AF_INET; // IPv4
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_flags = AI_PASSIVE; // listen on all IP addresses

    int err;
    if ((err = getaddrinfo(NULL, port, &hints, &ai))) {
        handle_listen_error(ai, -1, port); // could not determine address
    }

    // create a socket
    int listenfd = socket(AF_INET, SOCK_STREAM, 0);
    if (listenfd < 0) {
        handle_listen_error(ai, -1, port);
    }

    // allow address (port number) to be reused immediately
    int optVal = 1;
    if (setsockopt(listenfd, SOL_SOCKET, SO_REUSEADDR, &optVal, sizeof(int))
            < 0) {
        handle_listen_error(ai, listenfd, port);
    }

    // bind socket to address
    if (bind(listenfd, ai->ai_addr, sizeof(struct sockaddr)) < 0) {
        handle_listen_error(ai, listenfd, port);
    }

    freeaddrinfo(ai); // free after successful bind to prevent memory leak

    // indicate willingness to listen on socket - connections can now be queued
    if (listen(listenfd, LISTEN_BACKLOG) < 0) {
        handle_listen_error(NULL, listenfd, port);
    }

    return listenfd;
}

/* handle_player_disconnect()
 * --------------------------
 * Handles cleanup when player disconnects by releasing semaphore, update server
 * stats, close socket, free player memory
 *
 * stats: pointer to ServerStats
 * player: pointer to PlayerInfo
 */
void handle_player_disconnect(ServerStats* stats, PlayerInfo* player)
{
    if (stats == NULL || player == NULL) {
        return;
    }

    // release connection slot so another player can join
    sem_post(&stats->connectionSlots);

    // update number of currently connected players
    pthread_mutex_lock(&stats->lock);
    stats->playersConnected--;
    pthread_mutex_unlock(&stats->lock);

    close(player->fd);
    free(player);
}

/* add_player_to_game()
 * --------------------
 * Adds player to a game and updates game and player structures
 *
 * game: pointer to Game struct
 * player: pointer to PlayerInfo struct
 */
void add_player_to_game(Game* game, PlayerInfo* player)
{
    pthread_mutex_lock(&game->lock); // protect shared game state

    int playerIndex = game->numPlayers;
    game->players[playerIndex] = player;
    player->game = game;
    game->numPlayers++;

    pthread_mutex_unlock(&game->lock);
}

/* client_thread()
 * ---------------
 * Thread function for handling single client connection by signalling greeting,
 * reading player name/game, joining game, starting game if full
 *
 * arg: pointer to PlayerThread struct
 *
 * Returns: NULL
 */
void* client_thread(void* arg)
{
    PlayerThread* threadContext = (PlayerThread*)arg;
    PlayerInfo* player = threadContext->player;
    Server* server = threadContext->server;
    ServerStats* stats = threadContext->stats;
    const char* serverGreeting = threadContext->greeting;
    free(threadContext); // free wrapper struct

    int fd = player->fd;

    dprintf(fd, "M%s\n", serverGreeting); // signal player greeting message

    char* playerName = read_line_fd(fd);
    if (!playerName) {
        handle_player_disconnect(stats, player);
        return NULL;
    }
    strncpy(player->name, playerName, sizeof(player->name) - 1);
    player->name[sizeof(player->name) - 1] = '\0';
    free(playerName);

    char* gameName = read_line_fd(fd);
    if (!gameName) {
        handle_player_disconnect(stats, player);
        return NULL;
    }

    // find / create pending game
    Game* game = find_pending_game(server, gameName);
    if (!game) {
        game = add_pending_game(server, gameName, serverGreeting);
    }
    free(gameName);

    add_player_to_game(game, player);

    // start game if full
    if (game->numPlayers == MAX_PLAYERS) {
        remove_pending_game(server, game);
        game_thread(game, stats);
    }

    return NULL;
}

/* process_connections()
 * ---------------------
 * Main loop accepting client connections and spawning threads for each
 *
 * fdServer: server listening socket
 * greeting: greeting message
 * server: pointer to Server struct
 * stats: pointer to ServerStats
 */
void process_connections(
        int fdServer, const char* greeting, Server* server, ServerStats* stats)
{
    int fd;
    struct sockaddr_in clientAddr;
    socklen_t clientAddrSize;

    // repeatedly accept connections and process data
    while (1) {
        clientAddrSize = sizeof(struct sockaddr_in);

        // wait for available connection slot before accepting
        sem_wait(&stats->connectionSlots);

        fd = accept(fdServer, (struct sockaddr*)&clientAddr, &clientAddrSize);
        if (fd < 0) {
            perror("Error accepting connection");
            // release reserved slot
            sem_post(&stats->connectionSlots);
            exit(1);
        }

        // increment stats after accepting
        pthread_mutex_lock(&stats->lock);
        stats->playersConnected++;
        stats->totalPlayers++;
        pthread_mutex_unlock(&stats->lock);

        // create a thread to deal with client
        PlayerInfo* info = malloc(sizeof(PlayerInfo));
        info->fd = fd;
        info->game = NULL;

        PlayerThread* threadContext = malloc(sizeof(PlayerThread));
        threadContext->player = info;
        threadContext->server = server;
        threadContext->greeting = greeting;
        threadContext->stats = stats;

        pthread_t threadID;
        pthread_create(&threadID, NULL, client_thread, threadContext);
        pthread_detach(threadID);
    }
}

/* print_usage_and_exit()
 * ----------------------
 * Prints usage information and exits with invalid arguments status
 */
void print_usage_and_exit(void)
{
    fprintf(stderr,
            "Usage: ./ratsserver connectionlimit greeting [portnumber]\n");
    exit(EXIT_STATUS_INVALID_ARGS);
}

/* start_sighup_thread()
 * ---------------------
 * Starts detached thread to handle SIGHUP signals and print server stats
 *
 * stats: pointer to ServerStats
 */
void start_sighup_thread(ServerStats* stats)
{
    pthread_t sigThread;
    pthread_create(&sigThread, NULL, sighup_thread, stats);
    pthread_detach(sigThread);
}

/* parse_args()
 * ------------
 * Parses command line arguments for connection limit, greeting, and optional
 * port
 *
 * argc: argument count
 * argv: argument vector
 * connectionLimit: pointer to store parsed connection limit
 * greeting: pointer to store greeting string
 * portNumber: pointer to store port number string
 */
void parse_args(int argc, char** argv, int* connectionLimit, char** greeting,
        char** portNumber)
{
    if (argc < MIN_CMD_LINE_ARGS || argc > MAX_CMD_LINE_ARGS) {
        print_usage_and_exit();
    }

    *connectionLimit = atoi(argv[CONNECTION_LIMIT_ARG]);
    *greeting = argv[GREETING_ARG];
    if (argc == MAX_CMD_LINE_ARGS) {
        *portNumber = argv[PORTNUMBER_ARG];
    } else {
        *portNumber = "0";
    }

    // check for empty strings
    if (strlen(argv[CONNECTION_LIMIT_ARG]) == 0 || strlen(*greeting) == 0
            || (*portNumber && strlen(*portNumber) == 0)) {
        print_usage_and_exit();
    }

    if (!is_valid_connection_limit(argv[CONNECTION_LIMIT_ARG])) {
        print_usage_and_exit();
    }
}

/* main()
 * ------
 * Entry point of ratsserver program. Initialises server statistics, handles
 * signals, sets up listening socket, and processes incoming client connections
 *
 * argc: number of command-line arguments
 * argv: array of command-line argument strings
 *
 * Returns: exit status code (0 on success)
 */
int main(int argc, char** argv)
{
    // block sigpipe & sighup to prevent server crash on closed sockets
    block_sigpipe_sighup();

    ServerStats stats = {0};
    pthread_mutex_init(&stats.lock, NULL);

    start_sighup_thread(&stats);

    int connectionLimit;
    char* greeting;
    char* portNumber;
    parse_args(argc, argv, &connectionLimit, &greeting, &portNumber);

    stats.connectionLimit = connectionLimit;
    int maxConnections;
    if (stats.connectionLimit == 0) {
        maxConnections = INT_MAX;
    } else {
        maxConnections = stats.connectionLimit;
    }

    if (sem_init(&stats.connectionSlots, 0, maxConnections) != 0) {
        perror("sem_init failed");
        exit(EXIT_STATUS_INVALID_ARGS);
    }

    Server server;
    init_server(&server);

    int fdServer = open_listen(portNumber);

    // print actual port number we're listening to
    struct sockaddr_in addr;
    socklen_t addrLen = sizeof(addr);
    if (getsockname(fdServer, (struct sockaddr*)&addr, &addrLen) == 0) {
        fprintf(stderr, "%d\n", ntohs(addr.sin_port));
        fflush(stderr);
    }

    process_connections(fdServer, greeting, &server, &stats);

    sem_destroy(&stats.connectionSlots);
    pthread_mutex_destroy(&stats.lock);

    return 0;
}
