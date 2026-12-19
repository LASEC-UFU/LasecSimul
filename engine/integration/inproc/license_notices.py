"""Classify explicit notices without resolving licensing compatibility.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import re


def classify(text):
    flat = ' '.join(re.sub(r'[*/#]', ' ', text).split())
    identifiers = sorted(set(s.strip() for s in re.findall(r'SPDX-License-Identifier:\s*([^\r\n*]+)', text)))
    if re.search(r'contributions\s+after\s+2012-01-13', flat, re.I):
        return {'license': 'historical-contributions', 'attention': 'historical-gpl2', 'identifiers': identifiers}
    if identifiers:
        if len(identifiers) != 1:
            return {'license': 'multiple-SPDX-notices', 'attention': 'review', 'identifiers': identifiers}
        ident = identifiers[0]
        if 'WITH' in ident or re.search(r'\b(?:AND|OR)\b', ident):
            attention = 'review-expression'
        elif ident in ('GPL-2.0', 'GPL-2.0-only', 'GPL-v2-only'):
            attention = 'gpl2-only'
        else:
            attention = 'none'
        return {'license': ident, 'attention': attention, 'identifiers': identifiers}
    # Match the permission statement, not every sentence mentioning GNU or GPL.
    notices = re.findall(r'(?:This (?:work|code|program|library) is (?:free software|licensed)|'
                         r'(?:under|terms of) the GNU (?:Lesser |Library )?General Public License)'
                         r'.*?(?:License\.|license\.|GPL v2\.|GPL,? version [\d.]+\.)', flat, re.I)
    notices = [n for n in notices if re.search(r'general public license|gnu (?:l?gpl)', n, re.I)]
    # The standard grant ends in "later version.", not "License.". Match
    # the complete permission clause, without borrowing later warranty prose.
    notices += re.findall(
        r'This (?:program|library) is free software; you can redistribute it and or '
        r'modify it under the terms of the GNU (?:Lesser |Library )?General Public '
        r'License as published by the Free Software Foundation; either version '
        r'(?:2\.1|2\.0|3\.0|2|3) of the License, or \(at your option\) any later version\.',
        flat, re.I)
    # Short notices ending in "version 2 or later" do not end with "License".
    notices += re.findall(r'(?:This work|This code) is licensed.*?\.', flat, re.I)
    notices = sorted(set(notices))
    if notices:
        permissive = []
        if re.search(r'permission is hereby granted', flat, re.I): permissive.append('MIT-style-notice')
        if re.search(r'redistribution and use in source and binary forms', flat, re.I): permissive.append('BSD-style-notice')
        if permissive:
            return {'license': 'mixed-GNU-permissive-notices', 'attention': 'review',
                    'notices': notices, 'permissiveNotices': permissive}
        results = set()
        for notice in notices:
            lesser = bool(re.search(r'lesser|library general|\blgpl\b', notice, re.I))
            family = 'LGPL' if lesser else 'GPL'
            version = re.search(r'(?:version\s*|\bv)(2\.1|2\.0|3\.0|2|3)\b', notice, re.I)
            if not version:
                results.add('unresolved-GPL-notice'); continue
            number = version[1] if '.' in version[1] else version[1]+'.0'
            if family == 'GPL' and number == '2.1':
                results.add('unresolved-GPL-notice'); continue
            if re.search(r'(?:any\s+)?later', notice, re.I):
                results.add(f'{family}-{number}-or-later')
            elif re.search(r'either version 2.*?version 3', notice, re.I):
                results.add(f'({family}-2.0-only OR {family}-3.0-only)')
            else:
                results.add(f'{family}-{number}-only')
        if len(results) != 1 or 'unresolved-GPL-notice' in results:
            return {'license': 'mixed-or-unresolved-text', 'attention': 'review', 'notices': notices}
        license = results.pop()
        return {'license': license, 'attention': 'gpl2-only' if license == 'GPL-2.0-only' else 'none', 'notices': notices}
    if re.search(r'permission is hereby granted', flat, re.I):
        return {'license': 'MIT-style-notice', 'attention': 'none'}
    if re.search(r'redistribution and use in source and binary forms', flat, re.I):
        return {'license': 'BSD-style-notice', 'attention': 'none'}
    if re.search(r'licen[sc]e|copyright|\bgpl\b|public domain', flat, re.I):
        return {'license': 'unresolved-notice', 'attention': 'review'}
    return {'license': 'no-explicit-notice', 'attention': 'inheritance-review'}
