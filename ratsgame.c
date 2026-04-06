#include "ratsgame.h"

void display_suit_cards(const char* cards)
{
    if (cards && strlen(cards) > 0) {
        for (int i = 0; cards[i] != '\0'; i++) {
            if (i > 0) {
                printf(" "); // space separation
            }
            printf("%c", cards[i]);
        }
    }
}

void display_hand(PlayerHand* hand)
{
    printf("S: ");
    display_suit_cards(hand->spades);
    printf("\n");

    printf("C: ");
    display_suit_cards(hand->clubs);
    printf("\n");

    printf("D: ");
    display_suit_cards(hand->diamonds);
    printf("\n");

    printf("H: ");
    display_suit_cards(hand->hearts);
    printf("\n");
}

char* get_suit_cards(PlayerHand* hand, char suit)
{
    switch (suit) {
    case 'S':
        return hand->spades;
    case 'C':
        return hand->clubs;
    case 'D':
        return hand->diamonds;
    case 'H':
        return hand->hearts;
    default:
        return NULL;
    }
}

void free_hand(PlayerHand* hand)
{
    free(hand->spades);
    hand->spades = NULL;
    free(hand->clubs);
    hand->clubs = NULL;
    free(hand->diamonds);
    hand->diamonds = NULL;
    free(hand->hearts);
    hand->hearts = NULL;
}

int get_rank_value(char rank)
{
    switch (rank) {
    case 'A':
        return RANK_ACE;
    case 'K':
        return RANK_KING;
    case 'Q':
        return RANK_QUEEN;
    case 'J':
        return RANK_JACK;
    case 'T':
        return RANK_TEN;
    case '9':
        return RANK_NINE;
    case '8':
        return RANK_EIGHT;
    case '7':
        return RANK_SEVEN;
    case '6':
        return RANK_SIX;
    case '5':
        return RANK_FIVE;
    case '4':
        return RANK_FOUR;
    case '3':
        return RANK_THREE;
    case '2':
        return RANK_TWO;
    default:
        return 0;
    }
}

int compare_ranks(const void* rankA, const void* rankB)
{
    // qsort passes void* pointers, so need to cast to char* & dereference
    const char* charA = (const char*)rankA;
    const char* charB = (const char*)rankB;
    char rank1 = *charA;
    char rank2 = *charB;

    int val1 = get_rank_value(rank1);
    int val2 = get_rank_value(rank2);
    return val2 - val1; // positive if rank2 > rank1 (descending)
}

void sort_cards_descending(char* cards)
{
    if (!cards || strlen(cards) == 0) {
        return;
    }

    int numCards = strlen(cards);
    qsort(cards, numCards, sizeof(char), compare_ranks);
}

void update_hand(PlayerHand* hand, char suit, char* updatedCards)
{
    switch (toupper(suit)) {
    case 'S':
        free(hand->spades);
        hand->spades = updatedCards;
        break;
    case 'C':
        free(hand->clubs);
        hand->clubs = updatedCards;
        break;
    case 'D':
        free(hand->diamonds);
        hand->diamonds = updatedCards;
        break;
    case 'H':
        free(hand->hearts);
        hand->hearts = updatedCards;
        break;
    default:
        free(updatedCards);
        break;
    }
}

void parse_hand(PlayerHand* hand, char* handStr)
{
    // free existing hand if any
    free_hand(hand);

    hand->spades = strdup("");
    hand->clubs = strdup("");
    hand->diamonds = strdup("");
    hand->hearts = strdup("");

    int handStrLen = strlen(handStr);

    for (int i = 0; i < handStrLen; i += 2) {
        if (i + 1 >= handStrLen) {
            break;
        }

        char rank = handStr[i];
        char suit = handStr[i + 1];

        char* suitCards = get_suit_cards(hand, suit);
        if (suitCards == NULL) {
            continue;
        }

        // append specific rank to appropriate suit
        int currSuitCardsLen = strlen(suitCards);
        char* updatedSuitCards = malloc(currSuitCardsLen + 2);
        if (currSuitCardsLen > 0) {
            strcpy(updatedSuitCards, suitCards);
        } else {
            updatedSuitCards[0] = '\0';
        }
        updatedSuitCards[currSuitCardsLen] = rank;
        updatedSuitCards[currSuitCardsLen + 1] = '\0';

        // update hand with new string
        update_hand(hand, suit, updatedSuitCards);
    }

    sort_cards_descending(hand->spades);
    sort_cards_descending(hand->clubs);
    sort_cards_descending(hand->diamonds);
    sort_cards_descending(hand->hearts);
}

bool is_valid_card(char rank, char suit, PlayerHand* hand, char leadingSuit)
{
    // checking card is valid
    if (suit != 'S' && suit != 'C' && suit != 'D' && suit != 'H') {
        return false;
    }

    // card with unknown rank
    if (get_rank_value(rank) == 0) {
        return false;
    }

    char* suitCards = get_suit_cards(hand, suit);
    if (!suitCards || strlen(suitCards) == 0) {
        return false;
    }

    bool cardFound = false;
    for (int i = 0; suitCards[i] != '\0'; i++) {
        if (suitCards[i] == rank) {
            cardFound = true;
            break;
        }
    }
    if (!cardFound) {
        return false;
    }

    // if player still holds lead suit cards, they must follow suit
    if (leadingSuit != '\0' && suit != leadingSuit) {
        char* leadCards = get_suit_cards(hand, leadingSuit);
        if (leadCards && strlen(leadCards) > 0) {
            return false;
        }
    }

    return true;
}

void remove_card(PlayerHand* hand, char suit, char rank)
{
    char* suitCards = get_suit_cards(hand, suit);
    if (suitCards == NULL || strlen(suitCards) == 0) {
        return;
    }

    int numCards = strlen(suitCards);
    char* updatedCards = malloc(numCards + 1); // +1 for null term
    int updatedCardsIndex = 0;
    bool cardRemoved = false;

    // copy all cards except one to remove
    for (int i = 0; i < numCards; i++) {
        if (cardRemoved || suitCards[i] != rank) {
            updatedCards[updatedCardsIndex++] = suitCards[i];
        } else {
            cardRemoved = true;
        }
    }
    updatedCards[updatedCardsIndex] = '\0';

    update_hand(hand, suit, updatedCards);

    sort_cards_descending(hand->spades);
    sort_cards_descending(hand->clubs);
    sort_cards_descending(hand->diamonds);
    sort_cards_descending(hand->hearts);
}
