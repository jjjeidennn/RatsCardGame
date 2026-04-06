#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <string.h>
#include <netdb.h>
#include <unistd.h>
#include <csse2310a4.h>
#include "ratsgame.h"

#define EXPECTED_CMD_LINE_ARGS 4
#define EXIT_STATUS_USAGE_ERROR 15
#define EXIT_STATUS_BAD_ARGS 1
#define EXIT_STATUS_CONNECT_FAIL 5
#define EXIT_STATUS_UNEXPECTED_MESSAGE 18
#define EXIT_STATUS_USER_QUIT 17
#define START_GAME_MESSAGE_LENGTH 16
#define CLIENTNAME_ARG 1
#define GAMENAME_ARG 2
#define PORTNUMBER_ARG 3

/* handle_unexpected_error()
 * -------------------------
 * Handles unexpected communication errors by printing error message, cleaning
 * up resources (player hand and file descriptor), and exiting program with
 * EXIT_STATUS_UNEXPECTED_MESSAGE
 *
 * hand: pointer to PlayerHand struct to free
 * fd: file descriptor to close
 */
void handle_unexpected_error(PlayerHand* hand, int fd)
{
    fprintf(stderr, "ratsclient: unexpected communication error\n");
    fflush(stderr);
    if (hand != NULL) {
        free_hand(hand);
    }
    if (fd >= 0) {
        close(fd);
    }
    exit(EXIT_STATUS_UNEXPECTED_MESSAGE);
}

/* get_valid_player_card()
 * -----------------------
 * Prompts the player to enter card, validates input, and ensures card follows
 * leading suit if applicable. Loops until valid card is entered. Exits if user
 * quits (stdin) or unexpected communication error (from stream)
 *
 * leadingSuit: suit that must be followed, or '\0' if leading
 * hand: pointer PlayerHand struct representing player's hand
 * from: input stream to read card from
 *
 * Returns: pointer to new allocated string containing valid card entered by
 * player (must be freed by caller)
 */
char* get_valid_player_card(char leadingSuit, PlayerHand* hand, FILE* from)
{
    while (true) {
        if (leadingSuit == '\0') {
            printf("Lead> ");
        } else {
            printf("[%c] play> ", leadingSuit);
        }
        fflush(stdout);

        char* line = read_line_stream(from);
        if (line == NULL) {
            if (from == stdin) {
                fprintf(stderr, "ratsclient: user has quit\n");
                fflush(stderr);
                exit(EXIT_STATUS_USER_QUIT);
            } else {
                handle_unexpected_error(hand, -1);
            }
        }

        // input must be exactly 2 chars
        if (strlen(line) != INPUT_CARD_LENGTH) {
            display_hand(hand);
            free(line);
            continue;
        }

        char rank = line[0];
        char suit = line[1];

        // check card is valid and follows suit if required
        if (!is_valid_card(rank, suit, hand, leadingSuit)) {
            display_hand(hand);
            free(line);
            continue;
        }

        fflush(stdout);
        return line;
    }
}

/* handle_connect_failure()
 * ------------------------
 * Handles failure to connect to server by printing error message to stderr,
 * freeing any allocated addrinfo, closing socket if open, and exiting with
 * EXIT_STATUS_CONNECT_FAIL
 *
 * ai: pointer to struct addrinfo used for connection
 * fd: socket file descriptor that may have been created
 */
void handle_connect_failure(struct addrinfo* ai, int fd)
{
    fprintf(stderr, "ratsclient: cannot connect to the server\n");
    fflush(stderr);

    if (ai != NULL) {
        freeaddrinfo(ai);
    }
    if (fd >= 0) {
        close(fd);
    }

    exit(EXIT_STATUS_CONNECT_FAIL);
}

/* connect_to_server()
 * -------------------
 * Connects to TCP server on localhost at given port. On failure, calls
 * handle_connect_failure() to clean up and exit
 *
 * port: string representing server port number
 *
 * Returns: file descriptor of connected socket
 */
int connect_to_server(const char* port)
{
    // obtained from net2.c (week9)
    struct addrinfo* ai = NULL;
    struct addrinfo hints;
    memset(&hints, 0, sizeof(struct addrinfo));
    hints.ai_family = AF_INET; // IPv4
    hints.ai_socktype = SOCK_STREAM; // TCP

    int err = getaddrinfo("localhost", port, &hints, &ai);
    if (err != 0) {
        handle_connect_failure(ai, -1);
    }

    // create socket and attempt to connect
    int fd = socket(AF_INET, SOCK_STREAM, 0); // 0 == use default protocol
    if (fd < 0) {
        handle_connect_failure(ai, -1);
    }

    if (connect(fd, ai->ai_addr, sizeof(struct sockaddr)) != 0) {
        handle_connect_failure(ai, fd);
    }

    freeaddrinfo(ai);
    return fd;
}

/* handle_hand_update()
 * --------------------
 * Updates player's hand from given hand string, displays updated hand, and
 * flushes stdout
 *
 * line: server message line starting with 'H' followed by hand info
 * hand: pointer to PlayerHand struct to be updated
 */
void handle_hand_update(char* line, PlayerHand* hand)
{
    parse_hand(hand, line + 1);
    display_hand(hand);
    fflush(stdout);
}

/* handle_play_card()
 * ------------------
 * Handles the process of playing a card during the player's turn, ensuring the
 * chosen card is valid and communicated to the server.
 *
 * leadingSuit: suit that must be followed, or '\0' if player leads
 * hand: pointer to PlayerHand struct representing player's hand
 * to: FILE stream to send chosen card to server
 * rankLastPlayed: pointer to store rank of last played card
 * suitLastPlayed: pointer to store suit of last played card
 */
void handle_play_card(char leadingSuit, PlayerHand* hand, FILE* to,
        char* rankLastPlayed, char* suitLastPlayed)
{
    display_hand(hand);
    fflush(stdout);

    char* card = get_valid_player_card(leadingSuit, hand, stdin);
    *rankLastPlayed = card[0];
    *suitLastPlayed = card[1];

    fprintf(to, "%s\n", card);
    fflush(to);
    free(card);
}

/* handle_play_accept()
 * --------------------
 * Handles updating player's hand when server confirms card play was accepted
 *
 * hand: pointer to PlayerHand struct representing player's hand
 * rankLastPlayed: pointer to the rank of last played card
 * suitLastPlayed: pointer to the suit of last played card
 */
void handle_play_accept(
        PlayerHand* hand, char* rankLastPlayed, char* suitLastPlayed)
{
    if (*rankLastPlayed != '\0' && *suitLastPlayed != '\0') {
        remove_card(hand, *suitLastPlayed, *rankLastPlayed);
        *rankLastPlayed = *suitLastPlayed = '\0';
    }
}

/* handle_info_message()
 * ---------------------
 * Handles informational messages from the server and updates
 * game state flags accordingly
 *
 * line: server message line starting with 'M'
 * gameStarted: pointer to boolean flag that tracks whether game started
 */
void handle_info_message(char* line, bool* gameStarted)
{
    printf("Info: %s\n", line + 1);
    fflush(stdout);
    if (strncmp(line + 1, "Starting the game", START_GAME_MESSAGE_LENGTH)
            == 0) {
        *gameStarted = true;
    }
}

/* exit_if_game_started()
 * ----------------------
 * Exits program with an unexpected error if game already started
 *
 * gameStarted: boolean flag indicating whether game started
 * hand: pointer to PlayerHand struct to free in case of exit
 */
void exit_if_game_started(bool gameStarted, PlayerHand* hand)
{
    if (gameStarted) {
        handle_unexpected_error(hand, -1);
    }
}

/* process_server_message()
 * ------------------------
 * Processes single message line from server and updates game state accordingly.
 * Calls appropriate handlers depending on message type
 *
 * line: message line from server
 * hand: pointer to PlayerHand struct representing player's hand
 * to: FILE stream to send data to server
 * leadingSuit: pointer to character storing current leading suit
 * rankLastPlayed: pointer to last played card's rank
 * suitLastPlayed: pointer to last played card's suit
 * gameActive: pointer to boolean flag indicating if game is active
 * gameStarted: pointer to boolean flag indicating if game has started
 */
void process_server_message(char* line, PlayerHand* hand, FILE* to,
        char* leadingSuit, char* rankLastPlayed, char* suitLastPlayed,
        bool* gameActive, bool* gameStarted)
{
    if (!line || strlen(line) == 0) {
        return;
    }
    switch (line[0]) {
    case 'M':
        handle_info_message(line, gameStarted);
        break;
    case 'O': // game over
        *gameActive = false;
        break;
    case 'H': // hand update
        exit_if_game_started(*gameStarted, hand);
        handle_hand_update(line, hand);
        break;
    case 'L': // lead card
        *leadingSuit = '\0';
        handle_play_card(
                *leadingSuit, hand, to, rankLastPlayed, suitLastPlayed);
        break;
    case 'P': // play card
        if (strlen(line) < 2) {
            return;
        }
        *leadingSuit = line[1];
        handle_play_card(
                *leadingSuit, hand, to, rankLastPlayed, suitLastPlayed);
        break;
    case 'A': // play accepted
        handle_play_accept(hand, rankLastPlayed, suitLastPlayed);
        break;
    default:
        handle_unexpected_error(hand, -1);
    }
}

/* main()
 * ------
 * Entry point of ratsclient program. Parses command line arguments,
 * connects to server, sends client and game info, and enters main
 * loop to process server messages until game ends or unexpected errors occur
 *
 * argc: number of command line arguments
 * argv: array of command line argument strings
 *
 * Returns: exit status code
 */
int main(int argc, char** argv)
{
    if (argc != EXPECTED_CMD_LINE_ARGS) {
        fprintf(stderr, "Usage: ./ratsclient clientname game portnum\n");
        fflush(stderr);
        exit(EXIT_STATUS_USAGE_ERROR);
    }
    if (strlen(argv[CLIENTNAME_ARG]) == 0 || strlen(argv[GAMENAME_ARG]) == 0
            || strlen(argv[PORTNUMBER_ARG]) == 0) {
        fprintf(stderr, "ratsclient: bad arguments\n");
        fflush(stderr);
        exit(EXIT_STATUS_BAD_ARGS);
    }

    // connect to server
    const char* port = argv[PORTNUMBER_ARG];
    int fd = connect_to_server(port);
    int fd2 = dup(fd);
    FILE* to = fdopen(fd, "w");
    FILE* from = fdopen(fd2, "r");

    // send client name & game name
    fprintf(to, "%s\n%s\n", argv[1], argv[2]);
    fflush(to);

    char* line;
    // game state variables
    PlayerHand hand = {NULL, NULL, NULL, NULL};
    char leadingSuit = '\0';
    char rankLastPlayed = '\0';
    char suitLastPlayed = '\0';
    bool gameActive = true;
    bool gameStarted = false;

    while (gameActive && (line = read_line_stream(from)) != NULL) {
        process_server_message(line, &hand, to, &leadingSuit, &rankLastPlayed,
                &suitLastPlayed, &gameActive, &gameStarted);
        free(line);
    }
    // unexpected server disconnect
    if (gameActive) {
        handle_unexpected_error(&hand, fd);
    }
    free_hand(&hand);
    close(fd);
    return 0;
}
