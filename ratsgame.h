#ifndef RATS_GAME_H
#define RATS_GAME_H

#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <string.h>
#include <ctype.h>

#define MAX_PLAYERS 4
#define INPUT_CARD_LENGTH 2
#define RANK_ACE 14
#define RANK_KING 13
#define RANK_QUEEN 12
#define RANK_JACK 11
#define RANK_TEN 10
#define RANK_NINE 9
#define RANK_EIGHT 8
#define RANK_SEVEN 7
#define RANK_SIX 6
#define RANK_FIVE 5
#define RANK_FOUR 4
#define RANK_THREE 3
#define RANK_TWO 2

// stores information about player's hand
typedef struct {
    char* spades; // spade cards in player's hand
    char* clubs; // club cards in player's hand
    char* diamonds; // diamond cards in player's hand
    char* hearts; // heart cards in player's hand
} PlayerHand;

/* display_suit_cards()
 * --------------------
 * Prints cards of single suit in space-separated format
 *
 * cards: string containing ranks of cards in specific suit
 */
void display_suit_cards(const char* cards);

/* display_hand()
 * --------------
 * Prints player's entire hand grouped by suit (spades, clubs, diamonds, hearts)
 * using display_suit_cards() for each suit
 *
 * hand: pointer to PlayerHand struct representing player's hand
 */
void display_hand(PlayerHand* hand);

/* get_suit_cards()
 * ----------------
 * Returns pointer to string of cards for specific suit in player's hand
 *
 * hand: pointer to PlayerHand struct
 * suit: character representin suit ('S', C', 'D', 'H')
 *
 * Returns: string of cards for specific suit, NULL if invalid suit
 */
char* get_suit_cards(PlayerHand* hand, char suit);

/* free_hand()
 * -----------
 * Frees memory allocated for each suit in player's hand and sets pointers
 * to NULL
 *
 * hand: pointer to PlayerHand struct whose memory is to be freed
 */
void free_hand(PlayerHand* hand);

/* get_rank_value()
 * ----------------
 * Converts a rank character ('A', 'K', 'Q', 'J', 'T', '2'-'9') to corresponding
 * integer value
 *
 * rank: character representing card rank
 *
 * Returns: integer value of rank, 0 if invalid
 */
int get_rank_value(char rank);

/* compare_ranks()
 * ---------------
 * Comparison function for qsort that orders card ranks in descending order
 *
 * rankA: pointer to first character (card rank)
 * rankB: pointer to second character (card rank)
 *
 * Returns: positive if rankB > rankA, negative if rankA > rankB, 0 if equal
 */
int compare_ranks(const void* rankA, const void* rankB);

/* sort_cards_descending()
 * -----------------------
 * Sorts string of card ranks in descending order using compare_ranks()
 *
 * cards: string containing card ranks to sort
 */
void sort_cards_descending(char* cards);

/* update_hand()
 * -------------
 * Replaces cards of specified suit in player's hand with new string.
 * Frees old memory and stores new cards
 *
 * hand: pointer to PlayerHand struct
 * suit: character representing suit ('S', 'C', 'D', 'H')
 * updatedCards: newly allocated string with updated cards (ownership
 * transferred)
 */
void update_hand(PlayerHand* hand, char suit, char* updatedCards);

/* parse_hand()
 * ------------
 * Converts string of alternating rank and suit characters into PlayerHand.
 * Existing hand is freed, each suit is updated, and cards are sorted
 * descending
 *
 * hand: pointer to PlayerHand struct to update
 * handStr: string representing hand (e.g., "AS2D..." rank-suit pairs)
 */
void parse_hand(PlayerHand* hand, char* handStr);

/* is_valid_card()
 * ---------------
 * Determines if given card is valid for play based on player's hand and
 * leading suit (if any). Checks that card exists in hand and follows
 * suit
 *
 * rank: character representing rank of card
 * suit: character representing suit of card
 * hand: pointer to PlayerHand struct
 * leadingSuit: suit that must be followed, or '\0' if player leads
 *
 * Returns: true if card is valid, otherwise false
 */
bool is_valid_card(char rank, char suit, PlayerHand* hand, char leadingSuit);

/* remove_card()
 * -------------
 * Removes specific card from player's hand and updates hand
 * accordingly. Hand is sorted after removal to maintain descending order of
 * cards
 *
 * hand: pointer to PlayerHand struct
 * suit: character representing suit of card to remove
 * rank: character representing rank of card to remove
 */
void remove_card(PlayerHand* hand, char suit, char rank);

#endif
