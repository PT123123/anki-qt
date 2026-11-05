import anki.backend_pb2 as b
import anki.collection_pb2 as c
import anki.decks_pb2 as d

deck = d.Deck(name="\u63a2\u9488\u724c\u7ec4", normal=d.Deck.Normal(config_id=1))
print("AddDeck", deck.SerializeToString().hex())

names = d.DeckNames(entries=[
    d.DeckNameId(id=1793844128140, name="Default"),
    d.DeckNameId(id=2, name="\u63a2\u9488\u724c\u7ec4"),
])
print("DeckNames", names.SerializeToString().hex())

close = c.CloseCollectionRequest(downgrade_to_schema11=False)
print("Close", close.SerializeToString().hex())

oid = c.OpChangesWithId(id=1793844128140)
print("OpChangesWithId", oid.SerializeToString().hex())

normal_only = d.Deck(name="A", normal=d.Deck.Normal())
print("DeckA", normal_only.SerializeToString().hex())

empty_names = d.DeckNames()
print("EmptyDeckNames", empty_names.SerializeToString().hex())
