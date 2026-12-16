# Confessional polls

Run `python Source/polls/catalog.py` for the text-free D1 seed. Reapplying it updates pool membership while preserving counters. Keep the per-language rows even when all translations share a result. The stable key is the first field of a dbMfZangeQA record. The packed save slot and the dialogue number are different identifiers.

Passing the path to the private audit directory also builds a local SQLite catalogue from the extracted database PACs. Do not distribute that catalogue. The initial grouping is a translation review and can be revised in VARIANTS. Only a question and both choices with equivalent meaning should be combined. The first answer is index zero.

The Worker uses a DB binding, a scheduled cleanup and server secrets PEPPER and VOTE_INTERVAL. Preserve the secrets on deployment. MIN_VOTES controls the minimum sample for displaying live results. Voting runs by default. Set OnlinePolls=false in the Catherine section of the INI and restart for offline-only play. The client contains no credentials.

The game submits a question number, language index and answer. The server holds aggregate counts and a temporary per-question HMAC derived from the connecting address. A shared network can therefore suppress votes by different players. The service does not return a duplicate flag. There is no offline submission queue.

Run test_catalog.py and compile client_test.cpp with C++20 for local checks. Running the client test with no arguments makes no network requests.
