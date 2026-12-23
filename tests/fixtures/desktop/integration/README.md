# DESKTOP-008A integration fixtures

The synthetic records in [desktop_integration_tests.cpp](../../../qt/desktop_integration_tests.cpp)
exercise the two models against an in-process scripted source for #1183.
#978 must carry the same ordered Twitch and StreamElements status values
or these fixtures must change. Features cover history, gap replay, refunds
and sending chat. Setup features and the QML panels remain with #426.

No contract issue is recorded for the four policy inputs. A future contract
must carry the same values or the fixtures must change. Evidence, catch-up
and first connection belong to a provider. Source selection belongs to the
installation. A missing policy stays absent. Only a fresh snapshot supplies
saved state, independently of the preview and save replies.
