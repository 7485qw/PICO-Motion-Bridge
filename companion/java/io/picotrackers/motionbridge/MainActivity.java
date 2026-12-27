package io.picotrackers.motionbridge;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.content.pm.PermissionInfo;
import android.content.res.ColorStateList;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.view.View;
import android.widget.Button;
import android.widget.ArrayAdapter;
import android.widget.LinearLayout;
import android.widget.ListView;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;

import java.io.IOException;
import java.util.Collections;
import java.util.List;

public final class MainActivity extends Activity {
    private static final int PAPER = Color.rgb(241, 247, 245);
    private static final int INK = Color.rgb(23, 50, 45);
    private static final int SECONDARY = Color.rgb(55, 87, 80);
    private static final int TEAL = Color.rgb(15, 105, 96);
    private static final String SPATIAL = "com.picovr.permission.SPATIAL_DATA";
    private static final int SPATIAL_REQUEST = 49;
    private final Handler handler = new Handler(Looper.getMainLooper());
    private TextView headline, endpoint, metrics, codes;
    private Button start, stop;
    private AlertDialog discoveryDialog;
    private Thread discoveryThread;
    private final Runnable update = new Runnable() {
        @Override public void run() {
            refresh();
            handler.postDelayed(this, 400);
        }
    };

    @Override protected void attachBaseContext(Context context) {
        super.attachBaseContext(AppLanguage.localize(context));
    }

    @Override protected void onCreate(Bundle state) {
        super.onCreate(state);
        getWindow().setStatusBarColor(PAPER);
        getWindow().setNavigationBarColor(PAPER);
        getWindow().getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_LIGHT_STATUS_BAR);
        ScrollView scroller = new ScrollView(this);
        scroller.setFillViewport(true);
        scroller.setBackgroundColor(PAPER);
        LinearLayout layout = new LinearLayout(this);
        layout.setOrientation(LinearLayout.VERTICAL);
        layout.setPadding(dp(24), dp(22), dp(24), dp(18));
        scroller.addView(layout);
        setContentView(scroller);

        TextView title = label(getString(R.string.screen_title), 28, INK);
        title.setTypeface(null, Typeface.BOLD);
        add(layout, title, 0);
        add(layout, label(getString(R.string.start_hint), 15, SECONDARY), 5);

        LinearLayout panel = new LinearLayout(this);
        panel.setOrientation(LinearLayout.VERTICAL);
        panel.setPadding(dp(17), dp(15), dp(17), dp(15));
        GradientDrawable card = new GradientDrawable();
        card.setColor(Color.WHITE);
        card.setCornerRadius(dp(12));
        panel.setBackground(card);
        add(layout, panel, 17);
        headline = label("", 19, TEAL);
        headline.setTypeface(null, Typeface.BOLD);
        add(panel, headline, 0);
        endpoint = label("", 14, SECONDARY);
        add(panel, endpoint, 7);
        metrics = label("", 15, INK);
        metrics.setLineSpacing(dp(4), 1);
        add(panel, metrics, 10);
        codes = label("", 12, SECONDARY);
        add(panel, codes, 8);

        LinearLayout row = new LinearLayout(this);
        row.setOrientation(LinearLayout.HORIZONTAL);
        add(layout, row, 12);
        start = button(getString(R.string.find_pc), true);
        start.setOnClickListener(v -> findComputer());
        addButton(row, start, 0);
        stop = button(getString(R.string.stop_forwarding), false);
        stop.setOnClickListener(v -> {
            startService(new Intent(this, BridgeService.class).setAction(BridgeService.STOP));
            refresh();
        });
        addButton(row, stop, 8);
        LinearLayout options = new LinearLayout(this);
        options.setOrientation(LinearLayout.HORIZONTAL);
        add(layout, options, 6);
        Button copy = button(getString(R.string.copy_diagnostics), false);
        copy.setOnClickListener(v -> {
            String report = headline.getText() + "\n" + endpoint.getText() + "\n" +
                    metrics.getText() + "\n" + codes.getText();
            getSystemService(ClipboardManager.class).setPrimaryClip(ClipData.newPlainText("Motion Bridge", report));
            Toast.makeText(this, R.string.diagnostics_copied, Toast.LENGTH_SHORT).show();
        });
        addButton(options, copy, 0);
        Button language = button("Language / 语言", false);
        language.setOnClickListener(v -> selectLanguage());
        addButton(options, language, 8);
        add(layout, label(getString(R.string.calibration_hint), 13, SECONDARY), 12);
    }

    @Override protected void onResume() {
        super.onResume();
        handler.post(update);
    }

    @Override protected void onPause() {
        handler.removeCallbacks(update);
        super.onPause();
    }

    @Override protected void onDestroy() {
        if (discoveryDialog != null) discoveryDialog.dismiss();
        super.onDestroy();
    }

    private void refresh() {
        BridgeService.Snapshot state = BridgeService.current;
        ComputerConnection connection = ComputerConnection.load(this);
        boolean active = BridgeService.active();
        boolean standby = BridgeService.waitingForSteamVr();
        headline.setText(standby ? R.string.pc_standby : state.headline());
        endpoint.setText(connection == null ? getString(R.string.connection_unset) :
                getString(R.string.connection_endpoint, connection.address, connection.port) +
                        (!active || standby ? "" : "  ·  " + getString(state.pc ? R.string.pc_confirmed : R.string.pc_waiting)));
        String physical = state.physical < 0 ? getString(R.string.unknown) : Integer.toString(state.physical);
        metrics.setText(getString(R.string.metrics, physical, state.joints, state.objects,
                getString(state.head ? R.string.head_valid : R.string.head_waiting), state.hz, state.poseHz));
        codes.setText(state.stage < 0 ? "" : getString(R.string.diagnostic_codes, state.state, state.result, state.message));
        start.setEnabled(!active);
        stop.setEnabled(active);
    }

    private void requestStart() {
        if (ComputerConnection.load(this) == null) {
            findComputer();
            return;
        }
        try {
            PermissionInfo permission = getPackageManager().getPermissionInfo(SPATIAL, 0);
            if (permission.getProtection() == PermissionInfo.PROTECTION_DANGEROUS &&
                    checkSelfPermission(SPATIAL) != PackageManager.PERMISSION_GRANTED) {
                requestPermissions(new String[]{SPATIAL}, SPATIAL_REQUEST);
                return;
            }
        } catch (PackageManager.NameNotFoundException ignored) {
            // Some PICO runtimes do not register the permission with Android.
        }
        launchBridge();
    }

    @Override public void onRequestPermissionsResult(int request, String[] permissions, int[] results) {
        super.onRequestPermissionsResult(request, permissions, results);
        if (request != SPATIAL_REQUEST) return;
        if (results.length == 1 && results[0] == PackageManager.PERMISSION_GRANTED) launchBridge();
        else Toast.makeText(this, R.string.permission_required, Toast.LENGTH_LONG).show();
    }

    private void launchBridge() {
        startForegroundService(new Intent(this, BridgeService.class).setAction(BridgeService.START));
        refresh();
    }

    private void selectLanguage() {
        int current = AppLanguage.selection(this);
        new AlertDialog.Builder(this).setTitle("Language / 语言")
                .setSingleChoiceItems(new String[]{getString(R.string.system_language), "English", "简体中文"},
                        current, (dialog, choice) -> {
                            dialog.dismiss();
                            if (choice == current) return;
                            AppLanguage.save(this, choice);
                            recreate();
                        })
                .setNegativeButton(R.string.cancel, null).show();
    }

    private void findComputer() {
        if (discoveryDialog != null || BridgeService.active()) return;
        LinearLayout field = new LinearLayout(this);
        field.setOrientation(LinearLayout.VERTICAL);
        field.setPadding(dp(22), dp(12), dp(22), dp(8));
        TextView status = label("", 15, SECONDARY);
        add(field, status, 0);
        ListView list = new ListView(this);
        ArrayAdapter<String> adapter = new ArrayAdapter<>(this, android.R.layout.simple_list_item_1);
        list.setAdapter(adapter);
        list.setVisibility(View.GONE);
        field.addView(list, new LinearLayout.LayoutParams(-1, dp(180)));
        AlertDialog dialog = new AlertDialog.Builder(this).setTitle(R.string.find_pc)
                .setView(field).setNegativeButton(R.string.cancel, null)
                .setNeutralButton(R.string.search_again, null).create();
        discoveryDialog = dialog;
        dialog.setOnDismissListener(ignored -> {
            discoveryDialog = null;
            if (discoveryThread != null) discoveryThread.interrupt();
        });
        dialog.setOnShowListener(ignored -> {
            Button retry = dialog.getButton(AlertDialog.BUTTON_NEUTRAL);
            retry.setOnClickListener(v -> scan(dialog, status, list, adapter, retry));
            scan(dialog, status, list, adapter, retry);
        });
        dialog.show();
    }

    private void scan(AlertDialog dialog, TextView status, ListView list, ArrayAdapter<String> adapter, Button retry) {
        retry.setEnabled(false);
        list.setVisibility(View.GONE);
        adapter.clear();
        status.setText(R.string.searching_pc);
        Context application = getApplicationContext();
        discoveryThread = new Thread(() -> {
            List<PcDiscovery.Computer> result;
            int emptyMessage = R.string.no_pc;
            try {
                result = PcDiscovery.find(application);
            } catch (IOException | SecurityException failure) {
                result = Collections.emptyList();
                emptyMessage = R.string.discovery_error;
                android.util.Log.w("PicoMotionBridge", "LAN discovery failed", failure);
            }
            final List<PcDiscovery.Computer> computers = result;
            final int hint = computers.isEmpty() ? emptyMessage : R.string.select_pc;
            if (Thread.currentThread().isInterrupted()) return;
            handler.post(() -> {
                if (discoveryDialog != dialog) return;
                retry.setEnabled(true);
                status.setText(hint);
                if (computers.isEmpty()) return;
                for (PcDiscovery.Computer pc : computers) {
                    String name = pc.name.isEmpty() ? getString(R.string.unnamed_pc) : pc.name;
                    adapter.add(name + "  ·  " + pc.connection.address +
                            (pc.standby ? "\n" + getString(R.string.pc_standby_list) : ""));
                }
                list.setVisibility(View.VISIBLE);
                list.setOnItemClickListener((parent, row, index, id) -> {
                    PcDiscovery.Computer chosen = computers.get(index);
                    chosen.connection.save(this);
                    BridgeService.selectComputer(chosen.standby);
                    dialog.dismiss();
                    requestStart();
                });
            });
        }, "PicoLanDiscovery");
        discoveryThread.start();
    }

    private int dp(int value) { return Math.round(value * getResources().getDisplayMetrics().density); }
    private TextView label(String text, int size, int color) {
        TextView view = new TextView(this);
        view.setText(text);
        view.setTextSize(size);
        view.setTextColor(color);
        view.setIncludeFontPadding(false);
        return view;
    }
    private void add(LinearLayout parent, View child, int margin) {
        LinearLayout.LayoutParams params = new LinearLayout.LayoutParams(-1, -2);
        params.topMargin = dp(margin);
        parent.addView(child, params);
    }
    private Button button(String text, boolean filled) {
        Button view = new Button(this);
        view.setText(text);
        view.setAllCaps(false);
        view.setTextColor(filled ? Color.WHITE : INK);
        int[][] states = {{-android.R.attr.state_enabled}, {}};
        view.setBackgroundTintList(new ColorStateList(states, new int[]{
                Color.rgb(177, 190, 185), filled ? TEAL : Color.rgb(213, 232, 227)}));
        return view;
    }
    private void addButton(LinearLayout parent, View child, int margin) {
        child.setMinimumHeight(dp(49));
        LinearLayout.LayoutParams params = new LinearLayout.LayoutParams(0, -2, 1);
        params.leftMargin = dp(margin);
        parent.addView(child, params);
    }
}
