import 'dart:convert';
import 'dart:io';

import 'package:brighton/desktop.dart';
import 'package:brighton/desktop_guest.dart';
import 'package:flutter/material.dart';
import 'package:flutter_test/flutter_test.dart';

void main() {
  testWidgets(
    'a saved profile is ready while a profile missing files needs setup',
    (tester) async {
      final directory = Directory.systemTemp.createTempSync(
        'brighton-disk-status-',
      );
      addTearDown(() => directory.deleteSync(recursive: true));
      final guest = Directory('${directory.path}/10B500')..createSync();
      for (final name in desktopGuestFiles) {
        File('${guest.path}/$name').writeAsStringSync('test');
      }
      final preferences = File('${directory.path}/console.json');
      await tester.pumpWidget(
        MaterialApp(
          home: DesktopConsole(
            guestDataDirectory: directory,
            preferencesFile: preferences,
          ),
        ),
      );
      expect(find.text('Disk ready to start'), findsOneWidget);
      expect(find.text('640 × 960 · armv7'), findsOneWidget);
      expect(find.text('Disk has not been prepared'), findsNothing);
      expect(find.text('iOS setup'), findsNothing);
      expect(find.text('Disk size'), findsNothing);

      File('${guest.path}/disk.hfs').deleteSync();
      await tester.pumpWidget(const SizedBox());
      await tester.pumpWidget(
        MaterialApp(
          home: DesktopConsole(
            guestDataDirectory: directory,
            preferencesFile: preferences,
          ),
        ),
      );
      expect(find.text('iOS setup'), findsOneWidget);
      expect(find.text('Disk ready to start'), findsNothing);
      expect(find.text('Disk has not been prepared'), findsOneWidget);
      expect(find.text('Disk size'), findsOneWidget);
      expect(find.text('4 GiB'), findsOneWidget);

      await tester.tap(find.text('4 GiB'));
      await tester.pumpAndSettle();
      await tester.tap(find.text('8 GiB').last);
      await tester.pumpAndSettle();
      expect(find.text('8 GiB'), findsOneWidget);
      for (var i = 0; i < 50 && !preferences.existsSync(); i++) {
        await tester.runAsync(
          () => Future<void>.delayed(const Duration(milliseconds: 20)),
        );
        await tester.pump();
      }
      expect(preferences.existsSync(), isTrue);
      final saved =
          jsonDecode(preferences.readAsStringSync()) as Map<String, dynamic>;
      expect(saved['diskGiB'], 8);
    },
  );

  testWidgets(
    'settings shows current disk size and confirms before resizing an existing disk',
    (tester) async {
      final directory = Directory.systemTemp.createTempSync(
        'brighton-disk-resize-',
      );
      addTearDown(() => directory.deleteSync(recursive: true));
      final guest = Directory('${directory.path}/10B500')..createSync();
      for (final name in desktopGuestFiles) {
        File('${guest.path}/$name').writeAsStringSync('test');
      }
      final preferences = File('${directory.path}/console.json');
      await tester.pumpWidget(
        MaterialApp(
          home: DesktopConsole(
            guestDataDirectory: directory,
            preferencesFile: preferences,
          ),
        ),
      );
      await tester.tap(find.byTooltip('Settings'));
      await tester.pumpAndSettle();

      final row = find.widgetWithText(ListTile, 'Current disk size');
      expect(row, findsOneWidget);
      await tester.tap(row);
      await tester.pumpAndSettle();
      expect(find.byType(SimpleDialog), findsOneWidget);

      await tester.tap(find.text('8 GiB'));
      await tester.pumpAndSettle();
      expect(find.text('Resize the disk?'), findsOneWidget);
      expect(find.text('New size is 8 GiB.'), findsOneWidget);

      await tester.tap(find.text('Cancel'));
      await tester.pumpAndSettle();
      expect(find.text('Resize the disk?'), findsNothing);
    },
  );

  testWidgets(
    'delete button removes a managed guest disk after confirmation',
    (tester) async {
      final directory = Directory.systemTemp.createTempSync(
        'brighton-disk-delete-',
      );
      addTearDown(() {
        if (directory.existsSync()) directory.deleteSync(recursive: true);
      });
      final guest = Directory('${directory.path}/10B500')..createSync();
      for (final name in desktopGuestFiles) {
        File('${guest.path}/$name').writeAsStringSync('test');
      }
      final preferences = File('${directory.path}/console.json');
      await tester.pumpWidget(
        MaterialApp(
          home: DesktopConsole(
            guestDataDirectory: directory,
            preferencesFile: preferences,
          ),
        ),
      );
      expect(find.text('Disk ready to start'), findsOneWidget);
      final deleteButton = find.byTooltip('Delete current disk');
      expect(deleteButton, findsOneWidget);

      await tester.tap(deleteButton);
      await tester.pumpAndSettle();
      expect(find.text('Delete the current disk?'), findsOneWidget);
      await tester.tap(find.text('Cancel'));
      await tester.pumpAndSettle();
      expect(guest.existsSync(), isTrue);

      await tester.tap(find.byTooltip('Settings'));
      await tester.pumpAndSettle();
      final row = find.widgetWithText(ListTile, 'Delete current disk');
      expect(row, findsOneWidget);
      await tester.tap(row);
      await tester.pumpAndSettle();
      expect(find.text('Delete the current disk?'), findsOneWidget);
      await tester.tap(find.text('Confirm'));
      await tester.pumpAndSettle();
      for (var i = 0;
          i < 50 &&
              (guest.existsSync() ||
                  find
                      .widgetWithText(ListTile, 'Delete current disk')
                      .evaluate()
                      .isNotEmpty);
          i++) {
        await tester.runAsync(
          () => Future<void>.delayed(const Duration(milliseconds: 20)),
        );
        await tester.pump();
      }
      expect(guest.existsSync(), isFalse);
      expect(find.widgetWithText(ListTile, 'Delete current disk'), findsNothing);

      await tester.pageBack();
      await tester.pumpAndSettle();
      expect(find.text('Disk has not been prepared'), findsWidgets);
      expect(find.text('Disk size'), findsOneWidget);
    },
  );
}
